#include "globals.hlsli"
#include "lightingHF.hlsli"
#include "ShaderInterop_VXGI.h"
#include "voxelHF.hlsli"
#include "volumetricCloudsHF.hlsli"

PUSHCONSTANT(push, VXGIVoxelizerPushConstants);

RWStructuredBuffer<uint> output_atomic : register(u0);

inline float vxgi_cross2D(float2 a, float2 b)
{
	return a.x * b.y - a.y * b.x;
}

inline float vxgi_compute_texture_lod(in ShaderTextureSlot slot, float4 uv0, float4 uv1, float4 uv2, float areaVoxel)
{
	if (!slot.IsValid())
		return 0;
	float2 dim;
#ifndef DISABLE_SVT
	[branch]
	if (slot.sparse_residencymap_descriptor >= 0)
	{
		Texture2D<uint4> residency_map = bindless_textures_uint4[MakeUniformResourceIndex(slot.sparse_residencymap_descriptor)];
		residency_map.GetDimensions(dim.x, dim.y);
		dim *= SVT_TILE_SIZE;
	}
	else
#endif // DISABLE_SVT
	{
		Texture2D<half4> tex = slot.GetTexture();
		tex.GetDimensions(dim.x, dim.y);
	}
	float2 t0 = slot.GetUVSet() == 0 ? uv0.xy : uv0.zw;
	float2 t1 = slot.GetUVSet() == 0 ? uv1.xy : uv1.zw;
	float2 t2 = slot.GetUVSet() == 0 ? uv2.xy : uv2.zw;
	float areaUV = abs(vxgi_cross2D(t1 - t0, t2 - t0));
	float texelsPerVoxelSq = (dim.x * dim.y * areaUV) / max(areaVoxel, 1e-6);
	return 0.5 * log2(max(1.0, texelsPerVoxelSq));
}

inline float3 vxgi_compute_direct_lighting(float3 P, float3 N, in ShaderMaterial material, float4 baseColor)
{
	Lighting lighting;
	lighting.create(0, 0, 0, 0);

	Surface surface;
	surface.init();
	surface.P = P;
	surface.N = N;
	surface.create(material, baseColor, 0, 0);
	surface.roughness = material.GetRoughness();
	surface.sss = material.GetSSS();
	surface.layerMask = material.layerMask;
	surface.update();

	[branch]
	if (!directional_lights().empty())
	{
		ShaderEntityIterator iterator = directional_lights();
		for (uint entity_index = iterator.first_item(); entity_index < iterator.end_item(); ++entity_index)
		{
			ShaderEntity light = load_entity(entity_index);
			if (light.IsStaticLight())
				continue;
			light_directional(light, surface, lighting);
		}
	}

	[branch]
	if (!spotlights().empty())
	{
		ShaderEntityIterator iterator = spotlights();
		for (uint entity_index = iterator.first_item(); entity_index < iterator.end_item(); ++entity_index)
		{
			ShaderEntity light = load_entity(entity_index);
			if (light.IsStaticLight())
				continue;
			light_spot(light, surface, lighting);
		}
	}

	[branch]
	if (!pointlights().empty())
	{
		ShaderEntityIterator iterator = pointlights();
		for (uint entity_index = iterator.first_item(); entity_index < iterator.end_item(); ++entity_index)
		{
			ShaderEntity light = load_entity(entity_index);
			if (light.IsStaticLight())
				continue;
			light_point(light, surface, lighting);
		}
	}

	[branch]
	if (!rectlights().empty())
	{
		ShaderEntityIterator iterator = rectlights();
		for (uint entity_index = iterator.first_item(); entity_index < iterator.end_item(); ++entity_index)
		{
			ShaderEntity light = load_entity(entity_index);
			if (light.IsStaticLight())
				continue;
			light_rect(light, surface, lighting);
		}
	}

	return lighting.direct.diffuse;
}

inline void vxgi_write_face(
	uint3 writecoord,
	uint res,
	uint face,
	float faceWeight,
	float areaWeight,
	float4 baseColor,
	float3 selfRadiance,
	float3 encN,
	bool opaqueSample)
{
	uint packedArea = PackVoxelChannel(areaWeight);
	if (packedArea == 0)
		return;

	uint base = vxgi_atomic_offset(writecoord, face, res);
	if (opaqueSample)
	{
		float w = faceWeight * areaWeight;
		float4 bc = max(0, baseColor) * w;
		InterlockedAdd(output_atomic[base + VOXELIZATION_CHANNEL_BASECOLOR_R], PackVoxelChannel(bc.r));
		InterlockedAdd(output_atomic[base + VOXELIZATION_CHANNEL_BASECOLOR_G], PackVoxelChannel(bc.g));
		InterlockedAdd(output_atomic[base + VOXELIZATION_CHANNEL_BASECOLOR_B], PackVoxelChannel(bc.b));
		InterlockedAdd(output_atomic[base + VOXELIZATION_CHANNEL_BASECOLOR_A], PackVoxelChannel(bc.a));
		if (any(selfRadiance > 0))
		{
			float3 sr = max(0, selfRadiance) * w;
			InterlockedAdd(output_atomic[base + VOXELIZATION_CHANNEL_SELFRADIANCE_R], PackVoxelChannel(sr.r));
			InterlockedAdd(output_atomic[base + VOXELIZATION_CHANNEL_SELFRADIANCE_G], PackVoxelChannel(sr.g));
			InterlockedAdd(output_atomic[base + VOXELIZATION_CHANNEL_SELFRADIANCE_B], PackVoxelChannel(sr.b));
		}
	}
	float3 encNW = encN * areaWeight;
	InterlockedAdd(output_atomic[base + VOXELIZATION_CHANNEL_NORMAL_X], PackVoxelChannel(encNW.x));
	InterlockedAdd(output_atomic[base + VOXELIZATION_CHANNEL_NORMAL_Y], PackVoxelChannel(encNW.y));
	InterlockedAdd(output_atomic[base + VOXELIZATION_CHANNEL_NORMAL_Z], PackVoxelChannel(encNW.z));
	InterlockedAdd(output_atomic[base + VOXELIZATION_CHANNEL_FRAGMENT_COUNTER], packedArea);
}

inline void vxgi_write_voxel(
	uint3 writecoord,
	uint res,
	float areaWeight,
	float4 baseColor,
	float3 selfRadiance,
	float3 N,
	bool opaqueSample)
{
	float3 direction_weights = abs(N);
	float3 encN = N * 0.5 + 0.5;
	if (direction_weights.x > 1e-4)
		vxgi_write_face(writecoord, res, N.x > 0 ? 0u : 1u, direction_weights.x, areaWeight, baseColor, selfRadiance, encN, opaqueSample);
	if (direction_weights.y > 1e-4)
		vxgi_write_face(writecoord, res, N.y > 0 ? 2u : 3u, direction_weights.y, areaWeight, baseColor, selfRadiance, encN, opaqueSample);
	if (direction_weights.z > 1e-4)
		vxgi_write_face(writecoord, res, N.z > 0 ? 4u : 5u, direction_weights.z, areaWeight, baseColor, selfRadiance, encN, opaqueSample);
}

inline void vxgi_shade_and_write(
	in ShaderMaterial material,
	float3 P0, float3 P1, float3 P2,
	float3 v0, float3 v1, float3 v2,
	float3 n0, float3 n1, float3 n2,
	float4 uv0, float4 uv1, float4 uv2,
	half4 c0, half4 c1, half4 c2,
	half3 emissiveBase,
	float baseColorLod,
	float emissiveLod,
	bool hasUVs,
	uint res,
	float areaWeight,
	float w0, float w1, float w2)
{
	float3 vpos = v0 * w0 + v1 * w1 + v2 * w2;
	if (any(vpos < 0) || any(vpos >= (float)res))
		return;
	uint3 writecoord = min((uint3)vpos, res - 1);

	float3 N = n0 * w0 + n1 * w1 + n2 * w2;
	if (!any(N))
		return;
	N = normalize(N);

	float4 baseColor = c0 * w0 + c1 * w1 + c2 * w2;
	float4 uvsets = hasUVs ? (uv0 * w0 + uv1 * w1 + uv2 * w2) : 0;

	[branch]
	if (hasUVs && material.textures[BASECOLORMAP].IsValid() && (GetFrame().options & OPTION_BIT_DISABLE_ALBEDO_MAPS) == 0)
	{
		baseColor *= material.textures[BASECOLORMAP].SampleLevel(sampler_linear_wrap, uvsets, baseColorLod);
	}

	if (material.GetAlphaTest() > 0 && baseColor.a < material.GetAlphaTest())
	{
		vxgi_write_voxel(writecoord, res, areaWeight, 0, 0, N, false);
		return;
	}

	float3 emissive = emissiveBase;
	[branch]
	if (hasUVs && any(emissive) && material.textures[EMISSIVEMAP].IsValid())
	{
		float4 emissiveMap = material.textures[EMISSIVEMAP].SampleLevel(sampler_linear_wrap, uvsets, emissiveLod);
		emissive *= emissiveMap.rgb * emissiveMap.a;
	}

	float3 P = P0 * w0 + P1 * w1 + P2 * w2;
	float3 directDiffuse = vxgi_compute_direct_lighting(P, N, material, baseColor);
	float3 selfRadiance = baseColor.rgb * (directDiffuse / PI) + emissive;

	vxgi_write_voxel(writecoord, res, areaWeight, baseColor, selfRadiance, N, true);
}

[numthreads(VXGI_VOXELIZE_GROUPSIZE, 1, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
	const uint res = GetFrame().vxgi.resolution;
	const float resF = (float)res;
	const VoxelClipMap clipmap = g_xVoxelizer.clipmap;

	const ShaderMeshInstance inst = load_instance(push.instanceIndex);
	const ShaderGeometry geometry = load_geometry(push.geometryIndex);
	const uint primitiveIndex = push.primitiveOffset + DTid.x;
	if (geometry.ib < 0 || geometry.vb_pos_wind < 0 || primitiveIndex * 3 + 2 >= geometry.indexCount)
		return;

	uint startIndex = primitiveIndex * 3 + geometry.indexOffset;
	Buffer<uint> ib = bindless_buffers_uint[descriptor_index(geometry.ib)];
	uint3 indices = uint3(ib[startIndex + 0], ib[startIndex + 1], ib[startIndex + 2]);

	Buffer<float4> vb_pos = bindless_buffers_float4[descriptor_index(geometry.vb_pos_wind)];
	float4x4 worldMat = inst.transform.GetMatrix();
	float3 P0 = mul(worldMat, float4(vb_pos[indices.x].xyz, 1)).xyz;
	float3 P1 = mul(worldMat, float4(vb_pos[indices.y].xyz, 1)).xyz;
	float3 P2 = mul(worldMat, float4(vb_pos[indices.z].xyz, 1)).xyz;

	float3 v0 = GetFrame().vxgi.world_to_clipmap(P0, clipmap) * resF;
	float3 v1 = GetFrame().vxgi.world_to_clipmap(P1, clipmap) * resF;
	float3 v2 = GetFrame().vxgi.world_to_clipmap(P2, clipmap) * resF;

	float3 triMin = min(v0, min(v1, v2));
	float3 triMax = max(v0, max(v1, v2));
	if (any(triMax < 0) || any(triMin >= resF))
		return;

	float3 absN = abs(cross(v1 - v0, v2 - v0));
	if (dot(absN, absN) < 1e-12)
		return;

	// Project onto dominant axis:
	float2 p0, p1, p2;
	if (absN.x >= absN.y && absN.x >= absN.z)
	{
		p0 = v0.yz; p1 = v1.yz; p2 = v2.yz;
	}
	else if (absN.y >= absN.z)
	{
		p0 = v0.zx; p1 = v1.zx; p2 = v2.zx;
	}
	else
	{
		p0 = v0.xy; p1 = v1.xy; p2 = v2.xy;
	}

	float area2D = vxgi_cross2D(p1 - p0, p2 - p0);
	if (abs(area2D) < 1e-8)
		return;

	int3 imin = clamp((int3)floor(triMin), 0, (int)res - 1);
	int3 imax = clamp((int3)floor(triMax), 0, (int)res - 1);
	const bool subVoxel = all(imin == imax);
	float subVoxelWeight = saturate(abs(area2D) * 0.5);
	if (subVoxel && PackVoxelChannel(subVoxelWeight) == 0)
		return;

	const ShaderMaterial material = load_material(geometry.materialIndex);

	float3 n0, n1, n2;
	[branch]
	if (geometry.vb_nor >= 0)
	{
		Buffer<float4> vb_nor = bindless_buffers_float4[descriptor_index(geometry.vb_nor)];
		float3x3 adjoint = inst.transformRaw.GetMatrixAdjoint();
		n0 = mul(adjoint, vb_nor[indices.x].xyz);
		n1 = mul(adjoint, vb_nor[indices.y].xyz);
		n2 = mul(adjoint, vb_nor[indices.z].xyz);
		n0 = any(n0) ? normalize(n0) : 0;
		n1 = any(n1) ? normalize(n1) : 0;
		n2 = any(n2) ? normalize(n2) : 0;
	}
	else
	{
		float3 fn = cross(P1 - P0, P2 - P0);
		fn = any(fn) ? normalize(fn) : float3(0, 1, 0);
		n0 = n1 = n2 = fn;
	}

	half4 baseColor = half4(material.GetBaseColor() * inst.GetColor());
	if (!material.IsTransparent())
		baseColor.a = 1;
	half4 c0 = baseColor, c1 = baseColor, c2 = baseColor;

	[branch]
	if (material.IsUsingVertexColors() && geometry.vb_col >= 0)
	{
		Buffer<float4> vb_col = bindless_buffers_float4[descriptor_index(geometry.vb_col)];
		c0 *= (half4)vb_col[indices.x];
		c1 *= (half4)vb_col[indices.y];
		c2 *= (half4)vb_col[indices.z];
		if (!material.IsTransparent())
		{
			c0.a = 1; c1.a = 1; c2.a = 1;
		}
	}

	half3 emissiveBase = material.GetEmissive() * inst.GetEmissive();

	bool hasUVs = false;
	float4 uv0 = 0, uv1 = 0, uv2 = 0;
	float baseColorLod = 0, emissiveLod = 0;
	[branch]
	if (geometry.vb_uvs >= 0)
	{
		hasUVs = true;
		Buffer<float4> vb_uvs = bindless_buffers_float4[descriptor_index(geometry.vb_uvs)];
		uv0 = lerp(geometry.uv_range_min.xyxy, geometry.uv_range_max.xyxy, vb_uvs[indices.x]);
		uv1 = lerp(geometry.uv_range_min.xyxy, geometry.uv_range_max.xyxy, vb_uvs[indices.y]);
		uv2 = lerp(geometry.uv_range_min.xyxy, geometry.uv_range_max.xyxy, vb_uvs[indices.z]);
		uv0.xy = mad(uv0.xy, material.texMulAdd.xy, material.texMulAdd.zw);
		uv1.xy = mad(uv1.xy, material.texMulAdd.xy, material.texMulAdd.zw);
		uv2.xy = mad(uv2.xy, material.texMulAdd.xy, material.texMulAdd.zw);

		if (!material.IsTransparent() && material.GetAlphaTest() == 0)
			baseColorLod = vxgi_compute_texture_lod(material.textures[BASECOLORMAP], uv0, uv1, uv2, abs(area2D));
		emissiveLod = vxgi_compute_texture_lod(material.textures[EMISSIVEMAP], uv0, uv1, uv2, abs(area2D));
	}

	if (subVoxel)
	{
		vxgi_shade_and_write(
			material, P0, P1, P2, v0, v1, v2, n0, n1, n2, uv0, uv1, uv2, c0, c1, c2,
			emissiveBase, baseColorLod, emissiveLod, hasUVs, res, subVoxelWeight,
			1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0
		);
		return;
	}

	int2 uv_min = clamp((int2)floor(min(p0, min(p1, p2))), 0, (int)res - 1);
	int2 uv_max = clamp((int2)floor(max(p0, max(p1, p2))), 0, (int)res - 1);

	float invArea2D = rcp(area2D);
	float2 pt0 = (float2)uv_min + 0.5;
	float w0_row = vxgi_cross2D(p1 - pt0, p2 - pt0) * invArea2D;
	float w1_row = vxgi_cross2D(p2 - pt0, p0 - pt0) * invArea2D;
	float dw0_du = (p1.y - p2.y) * invArea2D;
	float dw0_dv = (p2.x - p1.x) * invArea2D;
	float dw1_du = (p2.y - p0.y) * invArea2D;
	float dw1_dv = (p0.x - p2.x) * invArea2D;

	for (int v = uv_min.y; v <= uv_max.y; ++v)
	{
		float w0 = w0_row;
		float w1 = w1_row;
		for (int u = uv_min.x; u <= uv_max.x; ++u)
		{
			float w2 = 1.0 - w0 - w1;
			if (w0 >= 0 && w1 >= 0 && w2 >= 0)
			{
				vxgi_shade_and_write(
					material, P0, P1, P2, v0, v1, v2, n0, n1, n2, uv0, uv1, uv2, c0, c1, c2,
					emissiveBase, baseColorLod, emissiveLod, hasUVs, res, 1.0,
					w0, w1, w2
				);
			}
			w0 += dw0_du;
			w1 += dw1_du;
		}
		w0_row += dw0_dv;
		w1_row += dw1_dv;
	}
}

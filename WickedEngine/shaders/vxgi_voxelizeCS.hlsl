#include "globals.hlsli"
#include "lightingHF.hlsli"
#include "ShaderInterop_VXGI.h"
#include "voxelHF.hlsli"
#include "volumetricCloudsHF.hlsli"

// Single-pass wave-cooperative compute voxelizer:
// - Dispatched per visible opaque subset with push constants (wave-uniform instance/geometry/material).
// - Starts with 1 thread per triangle:
//     - Sub-voxel (1x1) triangles stamp in O(1).
//     - Small triangles (<= VXGI_SMALL_TRIANGLE_MAX_CELLS 2D cells) stamp inline per thread.
//     - Large triangles are deferred to a wave-cooperative loop where ALL lanes in the wave
//       (including culled and finished lanes) help rasterize them in parallel.

PUSHCONSTANT(push, VXGIVoxelizerPushConstants);

RWStructuredBuffer<uint> output_atomic : register(u0);

struct VXGIVoxelTriangle
{
	ShaderMaterial material;
	float3 P0, P1, P2;
	float3 n0, n1, n2;
	float4 uv0, uv1, uv2;
	half4 c0, c1, c2;
	half3 emissiveBase;
	float baseColorLod;
	float emissiveLod;
	bool hasUVs;
};

inline float3 vxgi_swizzle_to_uvw(float3 p, uint axis)
{
	if (axis == 0)
		return p.yzx;
	if (axis == 1)
		return p.zxy;
	return p.xyz;
}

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

inline bool vxgi_load_triangle_positions(
	in ShaderMeshInstance inst,
	in ShaderGeometry geometry,
	uint primitiveIndex,
	VoxelClipMap clipmap,
	float res,
	out uint3 indices,
	out float3 P0, out float3 P1, out float3 P2,
	out float3 v0, out float3 v1, out float3 v2)
{
	indices = 0;
	P0 = P1 = P2 = 0;
	v0 = v1 = v2 = 0;

	if (geometry.ib < 0 || geometry.vb_pos_wind < 0 || primitiveIndex * 3 + 2 >= geometry.indexCount)
		return false;

	uint startIndex = primitiveIndex * 3 + geometry.indexOffset;
	Buffer<uint> ib = bindless_buffers_uint[descriptor_index(geometry.ib)];
	indices.x = ib[startIndex + 0];
	indices.y = ib[startIndex + 1];
	indices.z = ib[startIndex + 2];

	Buffer<float4> vb_pos = bindless_buffers_float4[descriptor_index(geometry.vb_pos_wind)];
	float4x4 worldMat = inst.transform.GetMatrix();
	P0 = mul(worldMat, float4(vb_pos[indices.x].xyz, 1)).xyz;
	P1 = mul(worldMat, float4(vb_pos[indices.y].xyz, 1)).xyz;
	P2 = mul(worldMat, float4(vb_pos[indices.z].xyz, 1)).xyz;

	v0 = GetFrame().vxgi.world_to_clipmap(P0, clipmap) * res;
	v1 = GetFrame().vxgi.world_to_clipmap(P1, clipmap) * res;
	v2 = GetFrame().vxgi.world_to_clipmap(P2, clipmap) * res;

	float3 triMin = min(v0, min(v1, v2));
	float3 triMax = max(v0, max(v1, v2));
	if (any(triMax < 0) || any(triMin >= res))
		return false;

	return true;
}

inline void vxgi_load_triangle_attributes(
	in ShaderMeshInstance inst,
	in ShaderGeometry geometry,
	in ShaderMaterial material,
	uint3 indices,
	float3 P0, float3 P1, float3 P2,
	float areaVoxel,
	out VXGIVoxelTriangle tri)
{
	tri = (VXGIVoxelTriangle)0;
	tri.material = material;
	tri.P0 = P0;
	tri.P1 = P1;
	tri.P2 = P2;

	[branch]
	if (geometry.vb_nor >= 0)
	{
		Buffer<float4> vb_nor = bindless_buffers_float4[descriptor_index(geometry.vb_nor)];
		float3x3 adjoint = inst.transformRaw.GetMatrixAdjoint();
		float3 n0 = mul(adjoint, vb_nor[indices.x].xyz);
		float3 n1 = mul(adjoint, vb_nor[indices.y].xyz);
		float3 n2 = mul(adjoint, vb_nor[indices.z].xyz);
		tri.n0 = any(n0) ? normalize(n0) : 0;
		tri.n1 = any(n1) ? normalize(n1) : 0;
		tri.n2 = any(n2) ? normalize(n2) : 0;
	}
	else
	{
		float3 fn = cross(P1 - P0, P2 - P0);
		fn = any(fn) ? normalize(fn) : float3(0, 1, 0);
		tri.n0 = tri.n1 = tri.n2 = fn;
	}

	half4 baseColor = half4(material.GetBaseColor() * inst.GetColor());
	if (!material.IsTransparent())
	{
		baseColor.a = 1;
	}
	tri.c0 = baseColor;
	tri.c1 = baseColor;
	tri.c2 = baseColor;

	[branch]
	if (material.IsUsingVertexColors() && geometry.vb_col >= 0)
	{
		Buffer<float4> vb_col = bindless_buffers_float4[descriptor_index(geometry.vb_col)];
		tri.c0 *= (half4)vb_col[indices.x];
		tri.c1 *= (half4)vb_col[indices.y];
		tri.c2 *= (half4)vb_col[indices.z];
		if (!material.IsTransparent())
		{
			tri.c0.a = 1;
			tri.c1.a = 1;
			tri.c2.a = 1;
		}
	}

	tri.emissiveBase = material.GetEmissive() * inst.GetEmissive();

	[branch]
	if (geometry.vb_uvs >= 0)
	{
		tri.hasUVs = true;
		Buffer<float4> vb_uvs = bindless_buffers_float4[descriptor_index(geometry.vb_uvs)];
		tri.uv0 = lerp(geometry.uv_range_min.xyxy, geometry.uv_range_max.xyxy, vb_uvs[indices.x]);
		tri.uv1 = lerp(geometry.uv_range_min.xyxy, geometry.uv_range_max.xyxy, vb_uvs[indices.y]);
		tri.uv2 = lerp(geometry.uv_range_min.xyxy, geometry.uv_range_max.xyxy, vb_uvs[indices.z]);
		tri.uv0.xy = mad(tri.uv0.xy, material.texMulAdd.xy, material.texMulAdd.zw);
		tri.uv1.xy = mad(tri.uv1.xy, material.texMulAdd.xy, material.texMulAdd.zw);
		tri.uv2.xy = mad(tri.uv2.xy, material.texMulAdd.xy, material.texMulAdd.zw);

		if (material.IsTransparent() || material.GetAlphaTest() > 0)
		{
			tri.baseColorLod = 0;
		}
		else
		{
			tri.baseColorLod = vxgi_compute_texture_lod(material.textures[BASECOLORMAP], tri.uv0, tri.uv1, tri.uv2, areaVoxel);
		}
		tri.emissiveLod = vxgi_compute_texture_lod(material.textures[EMISSIVEMAP], tri.uv0, tri.uv1, tri.uv2, areaVoxel);
	}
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

inline void vxgi_stamp_face(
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

inline void vxgi_stamp_voxel_oriented(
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
	{
		vxgi_stamp_face(writecoord, res, N.x > 0 ? 0u : 1u, direction_weights.x, areaWeight, baseColor, selfRadiance, encN, opaqueSample);
	}
	if (direction_weights.y > 1e-4)
	{
		vxgi_stamp_face(writecoord, res, N.y > 0 ? 2u : 3u, direction_weights.y, areaWeight, baseColor, selfRadiance, encN, opaqueSample);
	}
	if (direction_weights.z > 1e-4)
	{
		vxgi_stamp_face(writecoord, res, N.z > 0 ? 4u : 5u, direction_weights.z, areaWeight, baseColor, selfRadiance, encN, opaqueSample);
	}
}

inline void vxgi_eval_and_stamp_bary(
	in VXGIVoxelTriangle tri,
	VoxelClipMap clipmap,
	uint res,
	float areaWeight,
	float w0, float w1, float w2)
{
	if (PackVoxelChannel(areaWeight) == 0)
		return;

	float3 N = tri.n0 * w0 + tri.n1 * w1 + tri.n2 * w2;
	if (!any(N))
		return;
	N = normalize(N);

	float3 P = tri.P0 * w0 + tri.P1 * w1 + tri.P2 * w2;
	float3 uvw = GetFrame().vxgi.world_to_clipmap(P, clipmap);
	if (!is_saturated(uvw))
		return;
	uint3 writecoord = min((uint3)floor(uvw * res), res - 1);

	float4 baseColor = tri.c0 * w0 + tri.c1 * w1 + tri.c2 * w2;
	float4 uvsets = tri.hasUVs ? (tri.uv0 * w0 + tri.uv1 * w1 + tri.uv2 * w2) : 0;

	[branch]
	if (tri.hasUVs && tri.material.textures[BASECOLORMAP].IsValid() && (GetFrame().options & OPTION_BIT_DISABLE_ALBEDO_MAPS) == 0)
	{
		baseColor *= tri.material.textures[BASECOLORMAP].SampleLevel(sampler_linear_wrap, uvsets, tri.baseColorLod);
	}

	// Preserve partial voxel occupancy for alpha-tested materials (e.g. foliage):
	if (tri.material.GetAlphaTest() > 0 && baseColor.a < tri.material.GetAlphaTest())
	{
		vxgi_stamp_voxel_oriented(writecoord, res, areaWeight, 0, 0, N, false);
		return;
	}

	float3 emissive = tri.emissiveBase;
	[branch]
	if (tri.hasUVs && any(emissive) && tri.material.textures[EMISSIVEMAP].IsValid())
	{
		float4 emissiveMap = tri.material.textures[EMISSIVEMAP].SampleLevel(sampler_linear_wrap, uvsets, tri.emissiveLod);
		emissive *= emissiveMap.rgb * emissiveMap.a;
	}

	float3 directDiffuse = vxgi_compute_direct_lighting(P, N, tri.material, baseColor);
	float3 selfRadiance = baseColor.rgb * (directDiffuse / PI) + emissive;

	vxgi_stamp_voxel_oriented(writecoord, res, areaWeight, baseColor, selfRadiance, N, true);
}

// Exact 2D triangle vs inset cell box [uv + 0.125, uv + 0.875] overlap test:
// Matches the 8x MSAA subsample footprint of the former hardware rasterizer
// (catches thin beams/edges without +1-voxel bloat on exact voxel boundaries),
// while stamping only a single voxel at the centroid-clamped surface point P.
inline bool vxgi_triangle_overlaps_box2D(
	float2 a, float2 b, float2 c,
	float2 ne0, float2 ne1, float2 ne2,
	float2 boxMin, float2 boxMax)
{
	float2 c0 = float2(ne0.x >= 0 ? boxMax.x : boxMin.x, ne0.y >= 0 ? boxMax.y : boxMin.y);
	if (dot(ne0, c0 - a) < 0)
		return false;
	float2 c1 = float2(ne1.x >= 0 ? boxMax.x : boxMin.x, ne1.y >= 0 ? boxMax.y : boxMin.y);
	if (dot(ne1, c1 - b) < 0)
		return false;
	float2 c2 = float2(ne2.x >= 0 ? boxMax.x : boxMin.x, ne2.y >= 0 ? boxMax.y : boxMin.y);
	if (dot(ne2, c2 - c) < 0)
		return false;
	return true;
}

inline void vxgi_stamp_cell_2D(
	in VXGIVoxelTriangle tri,
	VoxelClipMap clipmap,
	uint res,
	float3 p0, float3 p1, float3 p2,
	float2 ne0, float2 ne1, float2 ne2,
	float invArea2D,
	int2 uv)
{
	float2 cellMin = (float2)uv;
	if (!vxgi_triangle_overlaps_box2D(p0.xy, p1.xy, p2.xy, ne0, ne1, ne2, cellMin + 0.125, cellMin + 0.875))
		return;

	float2 pt = cellMin + 0.5;
	float w0 = vxgi_cross2D(p1.xy - pt, p2.xy - pt) * invArea2D;
	float w1 = vxgi_cross2D(p2.xy - pt, p0.xy - pt) * invArea2D;
	float w2 = 1.0 - w0 - w1;

	// Clamp barycentrics onto triangle (centroid):
	w0 = max(0.0, w0);
	w1 = max(0.0, w1);
	w2 = max(0.0, w2);
	float wsum = w0 + w1 + w2;
	float invSum = wsum > 0 ? rcp(wsum) : 0;
	w0 *= invSum;
	w1 *= invSum;
	w2 *= invSum;

	vxgi_eval_and_stamp_bary(tri, clipmap, res, 1.0, w0, w1, w2);
}

[numthreads(VXGI_VOXELIZE_GROUPSIZE, 1, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
	const uint res = GetFrame().vxgi.resolution;
	const float resF = (float)res;
	const VoxelClipMap clipmap = GetFrame().vxgi.clipmaps[g_xVoxelizer.clipmap_index];

	// Wave-uniform subset data:
	const ShaderMeshInstance inst = load_instance(push.instanceIndex);
	const ShaderGeometry geometry = load_geometry(push.geometryIndex);
	const ShaderMaterial material = load_material(geometry.materialIndex);

	const uint primitiveIndex = push.primitiveOffset + DTid.x;
	bool isLarge = false;

	// Stage 1: Per-thread triangle culling & immediate voxelization of sub-voxel / small triangles.
	// Note: Do NOT early-return before Stage 2 so culled/finished lanes stay active to help with large triangles!
	uint3 indices;
	float3 P0, P1, P2;
	float3 v0, v1, v2;
	if (vxgi_load_triangle_positions(inst, geometry, primitiveIndex, clipmap, resF, indices, P0, P1, P2, v0, v1, v2))
	{
		float3 geoN = cross(v1 - v0, v2 - v0);
		float3 absN = abs(geoN);
		if (dot(absN, absN) >= 1e-12)
		{
			uint axis = 2;
			if (absN.x >= absN.y && absN.x >= absN.z)
				axis = 0;
			else if (absN.y >= absN.z)
				axis = 1;

			float3 p0 = vxgi_swizzle_to_uvw(v0, axis);
			float3 p1 = vxgi_swizzle_to_uvw(v1, axis);
			float3 p2 = vxgi_swizzle_to_uvw(v2, axis);

			float3 pn = cross(p1 - p0, p2 - p0);
			float area2D = pn.z;
			if (abs(area2D) >= 1e-8)
			{
				int3 imin = clamp((int3)floor(min(v0, min(v1, v2))), 0, (int)res - 1);
				int3 imax = clamp((int3)floor(max(v0, max(v1, v2))), 0, (int)res - 1);

				if (all(imin == imax))
				{
					// Fast path: sub-voxel triangle weighted by its voxel-space area for proper partial occupancy
					float areaWeight = saturate(abs(area2D) * 0.5);
					if (PackVoxelChannel(areaWeight) > 0)
					{
						VXGIVoxelTriangle tri;
						vxgi_load_triangle_attributes(inst, geometry, material, indices, P0, P1, P2, abs(area2D), tri);
						vxgi_eval_and_stamp_bary(tri, clipmap, res, areaWeight, 1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0);
					}
				}
				else
				{
					float2 triMin2D = min(p0.xy, min(p1.xy, p2.xy));
					float2 triMax2D = max(p0.xy, max(p1.xy, p2.xy));
					int2 uv_min = clamp((int2)floor(triMin2D), 0, (int)res - 1);
					int2 uv_max = clamp((int2)floor(triMax2D), 0, (int)res - 1);
					int2 uv_size = uv_max - uv_min + 1;
					uint cellCount = (uint)(uv_size.x * uv_size.y);

					if (cellCount <= VXGI_SMALL_TRIANGLE_MAX_CELLS)
					{
						float winding = area2D >= 0 ? 1.0 : -1.0;
						float2 e01 = p1.xy - p0.xy;
						float2 e12 = p2.xy - p1.xy;
						float2 e20 = p0.xy - p2.xy;
						float2 ne0 = float2(-e01.y, e01.x) * winding;
						float2 ne1 = float2(-e12.y, e12.x) * winding;
						float2 ne2 = float2(-e20.y, e20.x) * winding;

						VXGIVoxelTriangle tri;
						vxgi_load_triangle_attributes(inst, geometry, material, indices, P0, P1, P2, abs(area2D), tri);

						float invArea2D = rcp(area2D);
						for (int v = uv_min.y; v <= uv_max.y; ++v)
						{
							for (int u = uv_min.x; u <= uv_max.x; ++u)
							{
								vxgi_stamp_cell_2D(tri, clipmap, res, p0, p1, p2, ne0, ne1, ne2, invArea2D, int2(u, v));
							}
						}
					}
					else
					{
						// Defer to Stage 2 so the whole wave cooperates on this large triangle:
						isLarge = true;
					}
				}
			}
		}
	}

	// Stage 2: Wave-cooperative rasterization of any large triangles in this wave.
	const uint laneIndex = WaveGetLaneIndex();
	const uint laneCount = WaveGetLaneCount();

	while (WaveActiveAnyTrue(isLarge))
	{
		const uint srcLane = WaveActiveMin(isLarge ? laneIndex : ~0u);
		if (laneIndex == srcLane)
		{
			isLarge = false;
		}

		// Broadcast only the primitive index (keeps live VGPR pressure minimal);
		// all lanes uniformly reload the shared triangle from L1 cache and divide its 2D cells:
		const uint largePrim = WaveReadLaneAt(primitiveIndex, srcLane);

		uint3 lIndices;
		float3 lP0, lP1, lP2;
		float3 lv0, lv1, lv2;
		if (vxgi_load_triangle_positions(inst, geometry, largePrim, clipmap, resF, lIndices, lP0, lP1, lP2, lv0, lv1, lv2))
		{
			float3 geoN = cross(lv1 - lv0, lv2 - lv0);
			float3 absN = abs(geoN);
			uint axis = 2;
			if (absN.x >= absN.y && absN.x >= absN.z)
				axis = 0;
			else if (absN.y >= absN.z)
				axis = 1;

			float3 p0 = vxgi_swizzle_to_uvw(lv0, axis);
			float3 p1 = vxgi_swizzle_to_uvw(lv1, axis);
			float3 p2 = vxgi_swizzle_to_uvw(lv2, axis);

			float3 pn = cross(p1 - p0, p2 - p0);
			float area2D = pn.z;

			float2 triMin2D = min(p0.xy, min(p1.xy, p2.xy));
			float2 triMax2D = max(p0.xy, max(p1.xy, p2.xy));
			int2 uv_min = clamp((int2)floor(triMin2D), 0, (int)res - 1);
			int2 uv_max = clamp((int2)floor(triMax2D), 0, (int)res - 1);
			int2 uv_size = uv_max - uv_min + 1;
			uint cellCount = (uint)(uv_size.x * uv_size.y);

			float winding = area2D >= 0 ? 1.0 : -1.0;
			float2 e01 = p1.xy - p0.xy;
			float2 e12 = p2.xy - p1.xy;
			float2 e20 = p0.xy - p2.xy;
			float2 ne0 = float2(-e01.y, e01.x) * winding;
			float2 ne1 = float2(-e12.y, e12.x) * winding;
			float2 ne2 = float2(-e20.y, e20.x) * winding;

			VXGIVoxelTriangle tri;
			vxgi_load_triangle_attributes(inst, geometry, material, lIndices, lP0, lP1, lP2, abs(area2D), tri);

			float invArea2D = rcp(area2D);
			for (uint cell = laneIndex; cell < cellCount; cell += laneCount)
			{
				int2 uv = uv_min + int2(cell % (uint)uv_size.x, cell / (uint)uv_size.x);
				vxgi_stamp_cell_2D(tri, clipmap, res, p0, p1, p2, ne0, ne1, ne2, invArea2D, uv);
			}
		}
	}
}

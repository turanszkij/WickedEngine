#ifndef WI_VXGI_VOXELIZE_HF
#define WI_VXGI_VOXELIZE_HF
#include "globals.hlsli"
#include "ShaderInterop_VXGI.h"
#include "voxelHF.hlsli"

struct VXGIVoxelTriangle
{
	ShaderMaterial material;
	float3 v0, v1, v2;
	float3 n0, n1, n2;
	float4 uv0, uv1, uv2;
	half4 c0, c1, c2;
	half3 emissiveBase;
	float baseColorLod;
	float emissiveLod;
	bool doubleSided;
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

inline int3 vxgi_unswizzle_from_uvw(int3 uvw, uint axis)
{
	if (axis == 0)
		return int3(uvw.z, uvw.x, uvw.y);
	if (axis == 1)
		return int3(uvw.y, uvw.z, uvw.x);
	return uvw;
}

inline float vxgi_cross2D(float2 a, float2 b)
{
	return a.x * b.y - a.y * b.x;
}

inline float vxgi_compute_texture_lod(in ShaderTextureSlot slot, float4 uv0, float4 uv1, float4 uv2, float areaVoxel)
{
	if (!slot.IsValid())
		return 0;
	Texture2D<half4> tex = slot.GetTexture();
	uint w, h;
	tex.GetDimensions(w, h);
	float2 t0 = slot.GetUVSet() == 0 ? uv0.xy : uv0.zw;
	float2 t1 = slot.GetUVSet() == 0 ? uv1.xy : uv1.zw;
	float2 t2 = slot.GetUVSet() == 0 ? uv2.xy : uv2.zw;
	float areaUV = abs(vxgi_cross2D(t1 - t0, t2 - t0));
	float texelsPerVoxelSq = (float(w) * float(h) * areaUV) / max(areaVoxel, 1e-6);
	return 0.5 * log2(max(1.0, texelsPerVoxelSq));
}

inline bool vxgi_load_triangle_positions(
	uint instanceIndex,
	uint geometryIndex,
	uint primitiveIndex,
	VoxelClipMap clipmap,
	float res,
	out ShaderMeshInstance inst,
	out ShaderGeometry geometry,
	out uint3 indices,
	out float3 P0, out float3 P1, out float3 P2,
	out float3 v0, out float3 v1, out float3 v2)
{
	inst = load_instance(instanceIndex);
	geometry = load_geometry(geometryIndex);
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
	uint3 indices,
	float3 P0, float3 P1, float3 P2,
	float3 v0, float3 v1, float3 v2,
	float areaVoxel,
	out VXGIVoxelTriangle tri)
{
	tri = (VXGIVoxelTriangle)0;
	tri.material = load_material(geometry.materialIndex);
	tri.v0 = v0;
	tri.v1 = v1;
	tri.v2 = v2;
	tri.doubleSided = ((geometry.flags & SHADERMESH_FLAG_DOUBLE_SIDED) != 0) || tri.material.IsDoubleSided();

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

	half4 baseColor = half4(tri.material.GetBaseColor() * inst.GetColor());
	if (!tri.material.IsTransparent())
	{
		baseColor.a = 1;
	}
	tri.c0 = baseColor;
	tri.c1 = baseColor;
	tri.c2 = baseColor;

	[branch]
	if (tri.material.IsUsingVertexColors() && geometry.vb_col >= 0)
	{
		Buffer<float4> vb_col = bindless_buffers_float4[descriptor_index(geometry.vb_col)];
		tri.c0 *= (half4)vb_col[indices.x];
		tri.c1 *= (half4)vb_col[indices.y];
		tri.c2 *= (half4)vb_col[indices.z];
		if (!tri.material.IsTransparent())
		{
			tri.c0.a = 1;
			tri.c1.a = 1;
			tri.c2.a = 1;
		}
	}

	tri.emissiveBase = tri.material.GetEmissive() * inst.GetEmissive();

	[branch]
	if (geometry.vb_uvs >= 0)
	{
		tri.hasUVs = true;
		Buffer<float4> vb_uvs = bindless_buffers_float4[descriptor_index(geometry.vb_uvs)];
		tri.uv0 = lerp(geometry.uv_range_min.xyxy, geometry.uv_range_max.xyxy, vb_uvs[indices.x]);
		tri.uv1 = lerp(geometry.uv_range_min.xyxy, geometry.uv_range_max.xyxy, vb_uvs[indices.y]);
		tri.uv2 = lerp(geometry.uv_range_min.xyxy, geometry.uv_range_max.xyxy, vb_uvs[indices.z]);
		tri.uv0.xy = mad(tri.uv0.xy, tri.material.texMulAdd.xy, tri.material.texMulAdd.zw);
		tri.uv1.xy = mad(tri.uv1.xy, tri.material.texMulAdd.xy, tri.material.texMulAdd.zw);
		tri.uv2.xy = mad(tri.uv2.xy, tri.material.texMulAdd.xy, tri.material.texMulAdd.zw);

		if (tri.material.IsTransparent() || tri.material.GetAlphaTest() > 0)
		{
			tri.baseColorLod = 0;
		}
		else
		{
			tri.baseColorLod = vxgi_compute_texture_lod(tri.material.textures[BASECOLORMAP], tri.uv0, tri.uv1, tri.uv2, areaVoxel);
		}
		tri.emissiveLod = vxgi_compute_texture_lod(tri.material.textures[EMISSIVEMAP], tri.uv0, tri.uv1, tri.uv2, areaVoxel);
	}
}

inline void vxgi_stamp_face(
	RWStructuredBuffer<uint> output_atomic,
	uint3 writecoord,
	uint res,
	uint face,
	float weight,
	float4 baseColor,
	float3 emissive,
	float3 encN)
{
	uint base = vxgi_atomic_offset(writecoord, face, res);
	float4 bc = baseColor * weight;
	InterlockedAdd(output_atomic[base + VOXELIZATION_CHANNEL_BASECOLOR_R], PackVoxelChannel(bc.r));
	InterlockedAdd(output_atomic[base + VOXELIZATION_CHANNEL_BASECOLOR_G], PackVoxelChannel(bc.g));
	InterlockedAdd(output_atomic[base + VOXELIZATION_CHANNEL_BASECOLOR_B], PackVoxelChannel(bc.b));
	InterlockedAdd(output_atomic[base + VOXELIZATION_CHANNEL_BASECOLOR_A], PackVoxelChannel(bc.a));
	if (any(emissive))
	{
		float3 em = emissive * weight;
		InterlockedAdd(output_atomic[base + VOXELIZATION_CHANNEL_EMISSIVE_R], PackVoxelChannel(em.r));
		InterlockedAdd(output_atomic[base + VOXELIZATION_CHANNEL_EMISSIVE_G], PackVoxelChannel(em.g));
		InterlockedAdd(output_atomic[base + VOXELIZATION_CHANNEL_EMISSIVE_B], PackVoxelChannel(em.b));
	}
	InterlockedAdd(output_atomic[base + VOXELIZATION_CHANNEL_NORMAL_X], PackVoxelChannel(encN.x));
	InterlockedAdd(output_atomic[base + VOXELIZATION_CHANNEL_NORMAL_Y], PackVoxelChannel(encN.y));
	InterlockedAdd(output_atomic[base + VOXELIZATION_CHANNEL_NORMAL_Z], PackVoxelChannel(encN.z));
	InterlockedAdd(output_atomic[base + VOXELIZATION_CHANNEL_FRAGMENT_COUNTER], 1);
}

inline void vxgi_stamp_voxel_oriented(
	RWStructuredBuffer<uint> output_atomic,
	uint3 writecoord,
	uint res,
	float4 baseColor,
	float3 emissive,
	float3 N)
{
	float3 direction_weights = abs(N);
	float3 encN = N * 0.5 + 0.5;
	if (direction_weights.x > 1e-4)
	{
		vxgi_stamp_face(output_atomic, writecoord, res, N.x > 0 ? 0u : 1u, direction_weights.x, baseColor, emissive, encN);
	}
	if (direction_weights.y > 1e-4)
	{
		vxgi_stamp_face(output_atomic, writecoord, res, N.y > 0 ? 2u : 3u, direction_weights.y, baseColor, emissive, encN);
	}
	if (direction_weights.z > 1e-4)
	{
		vxgi_stamp_face(output_atomic, writecoord, res, N.z > 0 ? 4u : 5u, direction_weights.z, baseColor, emissive, encN);
	}
}

inline void vxgi_eval_and_stamp_bary(
	RWStructuredBuffer<uint> output_atomic,
	in VXGIVoxelTriangle tri,
	uint3 writecoord,
	uint res,
	float w0, float w1, float w2)
{
	float4 baseColor = tri.c0 * w0 + tri.c1 * w1 + tri.c2 * w2;
	float4 uvsets = tri.hasUVs ? (tri.uv0 * w0 + tri.uv1 * w1 + tri.uv2 * w2) : 0;

	[branch]
	if (tri.hasUVs && tri.material.textures[BASECOLORMAP].IsValid() && (GetFrame().options & OPTION_BIT_DISABLE_ALBEDO_MAPS) == 0)
	{
		baseColor *= tri.material.textures[BASECOLORMAP].SampleLevel(sampler_linear_wrap, uvsets, tri.baseColorLod);
	}

	if (tri.material.GetAlphaTest() > 0 && baseColor.a < tri.material.GetAlphaTest())
		return;

	float3 emissive = tri.emissiveBase;
	[branch]
	if (tri.hasUVs && any(emissive) && tri.material.textures[EMISSIVEMAP].IsValid())
	{
		float4 emissiveMap = tri.material.textures[EMISSIVEMAP].SampleLevel(sampler_linear_wrap, uvsets, tri.emissiveLod);
		emissive *= emissiveMap.rgb * emissiveMap.a;
	}

	float3 N = tri.n0 * w0 + tri.n1 * w1 + tri.n2 * w2;
	if (!any(N))
		return;
	N = normalize(N);

	vxgi_stamp_voxel_oriented(output_atomic, writecoord, res, baseColor, emissive, N);
	if (tri.doubleSided)
	{
		vxgi_stamp_voxel_oriented(output_atomic, writecoord, res, baseColor, emissive, -N);
	}
}

// Exact 2D conservative triangle vs axis-aligned box [boxMin, boxMax] test (Schwarz-Seidel)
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
	RWStructuredBuffer<uint> output_atomic,
	in VXGIVoxelTriangle tri,
	uint axis,
	uint res,
	float3 p0, float3 p1, float3 p2,
	float2 ne0, float2 ne1, float2 ne2,
	float invArea2D,
	float dw_du, float dw_dv,
	float delta_w,
	float tri_w_min, float tri_w_max,
	int2 uv)
{
	float2 boxMin = (float2)uv;
	float2 boxMax = boxMin + 1.0;
	if (!vxgi_triangle_overlaps_box2D(p0.xy, p1.xy, p2.xy, ne0, ne1, ne2, boxMin, boxMax))
		return;

	float2 pt = boxMin + 0.5;
	float w0 = vxgi_cross2D(p1.xy - pt, p2.xy - pt) * invArea2D;
	float w1 = vxgi_cross2D(p2.xy - pt, p0.xy - pt) * invArea2D;
	float w2 = 1.0 - w0 - w1;

	// Clamp barycentrics onto triangle for conservative edge cells:
	w0 = max(0.0, w0);
	w1 = max(0.0, w1);
	w2 = max(0.0, w2);
	float wsum = w0 + w1 + w2;
	float invSum = wsum > 0 ? rcp(wsum) : 0;
	w0 *= invSum;
	w1 *= invSum;
	w2 *= invSum;

	float w_center = p0.z + dw_du * (pt.x - p0.x) + dw_dv * (pt.y - p0.y);
	float w_lo = max(tri_w_min, w_center - delta_w);
	float w_hi = min(tri_w_max, w_center + delta_w);
	int iw_min = clamp((int)floor(w_lo), 0, (int)res - 1);
	int iw_max = clamp((int)floor(w_hi), 0, (int)res - 1);

	// Evaluate surface attributes once per 2D cell, then stamp the 1-3 overlapped depth voxels:
	float4 baseColor = tri.c0 * w0 + tri.c1 * w1 + tri.c2 * w2;
	float4 uvsets = tri.hasUVs ? (tri.uv0 * w0 + tri.uv1 * w1 + tri.uv2 * w2) : 0;

	[branch]
	if (tri.hasUVs && tri.material.textures[BASECOLORMAP].IsValid() && (GetFrame().options & OPTION_BIT_DISABLE_ALBEDO_MAPS) == 0)
	{
		baseColor *= tri.material.textures[BASECOLORMAP].SampleLevel(sampler_linear_wrap, uvsets, tri.baseColorLod);
	}

	if (tri.material.GetAlphaTest() > 0 && baseColor.a < tri.material.GetAlphaTest())
		return;

	float3 emissive = tri.emissiveBase;
	[branch]
	if (tri.hasUVs && any(emissive) && tri.material.textures[EMISSIVEMAP].IsValid())
	{
		float4 emissiveMap = tri.material.textures[EMISSIVEMAP].SampleLevel(sampler_linear_wrap, uvsets, tri.emissiveLod);
		emissive *= emissiveMap.rgb * emissiveMap.a;
	}

	float3 N = tri.n0 * w0 + tri.n1 * w1 + tri.n2 * w2;
	if (!any(N))
		return;
	N = normalize(N);

	for (int iw = iw_min; iw <= iw_max; ++iw)
	{
		uint3 writecoord = (uint3)vxgi_unswizzle_from_uvw(int3(uv.x, uv.y, iw), axis);
		vxgi_stamp_voxel_oriented(output_atomic, writecoord, res, baseColor, emissive, N);
		if (tri.doubleSided)
		{
			vxgi_stamp_voxel_oriented(output_atomic, writecoord, res, baseColor, emissive, -N);
		}
	}
}

#endif // WI_VXGI_VOXELIZE_HF

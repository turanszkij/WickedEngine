#include "vxgi_voxelizeHF.hlsli"

// Pass 1 of compute voxelization:
// - Dispatched per visible opaque subset with push constants (wave-uniform instance/geometry/material).
// - Sub-voxel & small triangles (<= VXGI_SMALL_TRIANGLE_MAX_CELLS 2D cells) are stamped directly.
// - Large triangles are tiled into 8x8 dominant-axis tiles and appended for DispatchIndirect (Pass 2).

PUSHCONSTANT(push, VXGIVoxelizerPushConstants);

RWStructuredBuffer<uint> output_atomic : register(u0);
RWStructuredBuffer<VXGILargeTile> output_tiles : register(u1);
RWStructuredBuffer<uint> output_indirect : register(u2);

[numthreads(VXGI_VOXELIZE_GROUPSIZE, 1, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
	uint primitiveIndex = push.primitiveOffset + DTid.x;

	const uint res = GetFrame().vxgi.resolution;
	const float resF = (float)res;
	const VoxelClipMap clipmap = GetFrame().vxgi.clipmaps[g_xVoxelizer.clipmap_index];

	ShaderMeshInstance inst;
	ShaderGeometry geometry;
	uint3 indices;
	float3 P0, P1, P2;
	float3 v0, v1, v2;
	if (!vxgi_load_triangle_positions(push.instanceIndex, push.geometryIndex, primitiveIndex, clipmap, resF, inst, geometry, indices, P0, P1, P2, v0, v1, v2))
		return;

	int3 imin = clamp((int3)floor(min(v0, min(v1, v2))), 0, (int)res - 1);
	int3 imax = clamp((int3)floor(max(v0, max(v1, v2))), 0, (int)res - 1);

	float3 geoN = cross(v1 - v0, v2 - v0);
	float3 absN = abs(geoN);
	if (dot(absN, absN) < 1e-12)
		return;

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
	if (abs(area2D) < 1e-8)
		return;

	// Fast path: triangle fits entirely inside a single voxel (very common on high-poly meshes & coarse clipmaps)
	if (all(imin == imax))
	{
		VXGIVoxelTriangle tri;
		vxgi_load_triangle_attributes(inst, geometry, indices, P0, P1, P2, v0, v1, v2, abs(area2D), tri);
		vxgi_eval_and_stamp_bary(output_atomic, tri, (uint3)imin, res, 1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0);
		return;
	}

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

	if (cellCount <= VXGI_SMALL_TRIANGLE_MAX_CELLS)
	{
		VXGIVoxelTriangle tri;
		vxgi_load_triangle_attributes(inst, geometry, indices, P0, P1, P2, v0, v1, v2, abs(area2D), tri);

		float invArea2D = rcp(area2D);
		float dw_du = -pn.x * invArea2D;
		float dw_dv = -pn.y * invArea2D;
		float delta_w = max(0.0, 0.5 * (abs(dw_du) + abs(dw_dv)) - 1e-4);
		float tri_w_min = min(p0.z, min(p1.z, p2.z));
		float tri_w_max = max(p0.z, max(p1.z, p2.z));

		for (int v = uv_min.y; v <= uv_max.y; ++v)
		{
			for (int u = uv_min.x; u <= uv_max.x; ++u)
			{
				vxgi_stamp_cell_2D(
					output_atomic, tri, axis, res,
					p0, p1, p2, ne0, ne1, ne2,
					invArea2D, dw_du, dw_dv, delta_w,
					tri_w_min, tri_w_max, int2(u, v)
				);
			}
		}
	}
	else
	{
		// Large triangle: emit 8x8 tiles for DispatchIndirect pass
		int2 tile_min = uv_min / (int)VXGI_TILE_SIZE;
		int2 tile_max = uv_max / (int)VXGI_TILE_SIZE;

		for (int tv = tile_min.y; tv <= tile_max.y; ++tv)
		{
			for (int tu = tile_min.x; tu <= tile_max.x; ++tu)
			{
				float2 tileBoxMin = float2(tu, tv) * (float)VXGI_TILE_SIZE;
				float2 tileBoxMax = tileBoxMin + (float)VXGI_TILE_SIZE;
				if (!vxgi_triangle_overlaps_box2D(p0.xy, p1.xy, p2.xy, ne0, ne1, ne2, tileBoxMin, tileBoxMax))
					continue;

				uint tileIdx;
				InterlockedAdd(output_indirect[3], 1, tileIdx);
				if (tileIdx < VXGI_MAX_LARGE_TILES)
				{
					VXGILargeTile tile;
					tile.instanceIndex = push.instanceIndex;
					tile.geometryIndex = push.geometryIndex;
					tile.primitiveIndex = primitiveIndex;
					tile.packedTile = (axis & 3u) | ((uint(tu) & 0x3FFFu) << 2u) | ((uint(tv) & 0x3FFFu) << 16u);
					output_tiles[tileIdx] = tile;
				}
			}
		}
	}
}

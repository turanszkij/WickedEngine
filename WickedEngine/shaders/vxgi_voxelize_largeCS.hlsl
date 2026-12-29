#include "vxgi_voxelizeHF.hlsli"

// Pass 2 of compute voxelization (launched via DispatchIndirect):
// - One 8x8 threadgroup per large-triangle tile emitted in Pass 1.
// - All 64 threads share the exact same triangle (wave-uniform loads & material descriptors),
//   and each thread tests and stamps its single 2D dominant-axis cell.

StructuredBuffer<VXGILargeTile> input_tiles : register(t0);
RWStructuredBuffer<uint> output_atomic : register(u0);

[numthreads(VXGI_TILE_SIZE, VXGI_TILE_SIZE, 1)]
void main(uint3 Gid : SV_GroupID, uint3 GTid : SV_GroupThreadID)
{
	VXGILargeTile tile = input_tiles[Gid.x];
	uint axis = tile.packedTile & 3u;
	int2 tileOrigin = int2((tile.packedTile >> 2u) & 0x3FFFu, (tile.packedTile >> 16u) & 0x3FFFu) * (int)VXGI_TILE_SIZE;
	int2 uv = tileOrigin + (int2)GTid.xy;

	const uint res = GetFrame().vxgi.resolution;
	if (uv.x >= (int)res || uv.y >= (int)res)
		return;

	const float resF = (float)res;
	const VoxelClipMap clipmap = GetFrame().vxgi.clipmaps[g_xVoxelizer.clipmap_index];

	ShaderMeshInstance inst;
	ShaderGeometry geometry;
	uint3 indices;
	float3 P0, P1, P2;
	float3 v0, v1, v2;
	if (!vxgi_load_triangle_positions(tile.instanceIndex, tile.geometryIndex, tile.primitiveIndex, clipmap, resF, inst, geometry, indices, P0, P1, P2, v0, v1, v2))
		return;

	float3 p0 = vxgi_swizzle_to_uvw(v0, axis);
	float3 p1 = vxgi_swizzle_to_uvw(v1, axis);
	float3 p2 = vxgi_swizzle_to_uvw(v2, axis);

	// Early-out threads outside the triangle's 2D AABB before loading vertex attributes/materials:
	float2 triMin2D = min(p0.xy, min(p1.xy, p2.xy));
	float2 triMax2D = max(p0.xy, max(p1.xy, p2.xy));
	int2 uv_min = clamp((int2)floor(triMin2D), 0, (int)res - 1);
	int2 uv_max = clamp((int2)floor(triMax2D), 0, (int)res - 1);
	if (uv.x < uv_min.x || uv.x > uv_max.x || uv.y < uv_min.y || uv.y > uv_max.y)
		return;

	float3 pn = cross(p1 - p0, p2 - p0);
	float area2D = pn.z;
	if (abs(area2D) < 1e-8)
		return;

	float winding = area2D >= 0 ? 1.0 : -1.0;
	float2 e01 = p1.xy - p0.xy;
	float2 e12 = p2.xy - p1.xy;
	float2 e20 = p0.xy - p2.xy;
	float2 ne0 = float2(-e01.y, e01.x) * winding;
	float2 ne1 = float2(-e12.y, e12.x) * winding;
	float2 ne2 = float2(-e20.y, e20.x) * winding;

	float2 boxMin = (float2)uv;
	float2 boxMax = boxMin + 1.0;
	if (!vxgi_triangle_overlaps_box2D(p0.xy, p1.xy, p2.xy, ne0, ne1, ne2, boxMin, boxMax))
		return;

	VXGIVoxelTriangle tri;
	vxgi_load_triangle_attributes(inst, geometry, indices, P0, P1, P2, v0, v1, v2, abs(area2D), tri);

	float invArea2D = rcp(area2D);
	float dw_du = -pn.x * invArea2D;
	float dw_dv = -pn.y * invArea2D;
	float delta_w = max(0.0, 0.5 * (abs(dw_du) + abs(dw_dv)) - 1e-4);
	float tri_w_min = min(p0.z, min(p1.z, p2.z));
	float tri_w_max = max(p0.z, max(p1.z, p2.z));

	vxgi_stamp_cell_2D(
		output_atomic, tri, axis, res,
		p0, p1, p2, ne0, ne1, ne2,
		invArea2D, dw_du, dw_dv, delta_w,
		tri_w_min, tri_w_max, uv
	);
}

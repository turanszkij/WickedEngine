#include "globals.hlsli"

static const uint VOXEL_MS_GROUP_SIZE = 32;
static const uint VOXELS_PER_GROUP = 8; // 2x2x2 block of voxels
static const uint VOXEL_MS_MAX_VERTICES = VOXELS_PER_GROUP * 24;
static const uint VOXEL_MS_MAX_PRIMITIVES = VOXELS_PER_GROUP * 12;

// 6 faces x 4 corners matching -CUBE from cube.hlsli and voxelGS.hlsl face normals/winding:
// Face order matches cubemap_to_uv(facenormal).z: 0:+X, 1:-X, 2:+Y, 3:-Y, 4:+Z, 5:-Z
static const float3 VOXEL_CUBE_CORNERS[24] = {
	// Face 0 (+X)
	float3( 1.0, -1.0, -1.0),
	float3( 1.0,  1.0, -1.0),
	float3( 1.0,  1.0,  1.0),
	float3( 1.0, -1.0,  1.0),
	// Face 1 (-X)
	float3(-1.0, -1.0,  1.0),
	float3(-1.0,  1.0,  1.0),
	float3(-1.0,  1.0, -1.0),
	float3(-1.0, -1.0, -1.0),
	// Face 2 (+Y)
	float3( 1.0,  1.0, -1.0),
	float3(-1.0,  1.0, -1.0),
	float3(-1.0,  1.0,  1.0),
	float3( 1.0,  1.0,  1.0),
	// Face 3 (-Y)
	float3(-1.0, -1.0, -1.0),
	float3( 1.0, -1.0, -1.0),
	float3( 1.0, -1.0,  1.0),
	float3(-1.0, -1.0,  1.0),
	// Face 4 (+Z)
	float3( 1.0, -1.0,  1.0),
	float3( 1.0,  1.0,  1.0),
	float3(-1.0,  1.0,  1.0),
	float3(-1.0, -1.0,  1.0),
	// Face 5 (-Z)
	float3(-1.0, -1.0, -1.0),
	float3(-1.0,  1.0, -1.0),
	float3( 1.0,  1.0, -1.0),
	float3( 1.0, -1.0, -1.0),
};

struct MSOutput
{
	float4 pos : SV_Position;
	float4 col : COLOR;
};

groupshared uint shared_visible_count;
groupshared uint3 shared_coord[VOXELS_PER_GROUP];
groupshared half4 shared_face_colors[VOXELS_PER_GROUP][6];

[outputtopology("triangle")]
[numthreads(VOXEL_MS_GROUP_SIZE, 1, 1)]
void main(
	uint3 Gid : SV_GroupID,
	uint groupIndex : SV_GroupIndex,
	out indices uint3 triangles[VOXEL_MS_MAX_PRIMITIVES],
	out vertices MSOutput verts[VOXEL_MS_MAX_VERTICES]
)
{
	if (groupIndex == 0)
	{
		shared_visible_count = 0;
	}
	GroupMemoryBarrierWithGroupSync();

	const uint res = GetFrame().vxgi.resolution;
	uint clipmap_index = (uint)g_xColor.x;
	bool min_clip = false;
	uint z_group = Gid.z;
	if (clipmap_index == VXGI_CLIPMAP_COUNT)
	{
		min_clip = true;
		const uint gz_per_clipmap = (res + 1) / 2;
		clipmap_index = Gid.z / gz_per_clipmap;
		z_group = Gid.z % gz_per_clipmap;
	}

	VoxelClipMap clipmap = GetFrame().vxgi.clipmaps[clipmap_index];

	if (groupIndex < VOXELS_PER_GROUP)
	{
		uint3 local_offset = uint3(groupIndex & 1u, (groupIndex >> 1u) & 1u, (groupIndex >> 2u) & 1u);
		uint3 coord = uint3(Gid.x * 2, Gid.y * 2, z_group * 2) + local_offset;

		bool visible = all(coord < res);

		if (visible && min_clip && clipmap_index > 0)
		{
			float3 P = GetFrame().vxgi.clipmap_to_world((coord - 0.5) / (res - 2), clipmap);
			VoxelClipMap clipmap_below = GetFrame().vxgi.clipmaps[clipmap_index - 1];
			float3 diff = (P - clipmap_below.center) * GetFrame().vxgi.resolution_rcp / clipmap_below.voxelSize;
			float3 uvw = diff * float3(0.5f, -0.5f, 0.5f) + 0.5f;
			if (is_saturated(uvw))
			{
				visible = false;
			}
		}

		if (visible)
		{
			uint3 pixel = coord;
			pixel.y += clipmap_index * res;

			Texture3D<float4> voxels = bindless_textures3D[descriptor_index(GetFrame().vxgi.texture_radiance)];
			float4 face_colors[6] = {
				voxels[pixel + uint3(0 * res, 0, 0)],
				voxels[pixel + uint3(1 * res, 0, 0)],
				voxels[pixel + uint3(2 * res, 0, 0)],
				voxels[pixel + uint3(3 * res, 0, 0)],
				voxels[pixel + uint3(4 * res, 0, 0)],
				voxels[pixel + uint3(5 * res, 0, 0)],
			};

			if (
				face_colors[0].a != 0 ||
				face_colors[1].a != 0 ||
				face_colors[2].a != 0 ||
				face_colors[3].a != 0 ||
				face_colors[4].a != 0 ||
				face_colors[5].a != 0
				)
			{
				uint slot;
				InterlockedAdd(shared_visible_count, 1, slot);
				shared_coord[slot] = coord;
				[unroll]
				for (uint f = 0; f < 6; ++f)
				{
					float4 color = face_colors[f];
					if (color.a == 0)
					{
						// just to avoid invisible cube faces:
						color = float4(0, 0, 0, 1);
					}
					shared_face_colors[slot][f] = half4(color);
				}
			}
		}
	}

	GroupMemoryBarrierWithGroupSync();

	const uint visibleCount = shared_visible_count;
	SetMeshOutputCounts(visibleCount * 24, visibleCount * 12);

	if (visibleCount == 0)
		return;

	for (uint vi = groupIndex; vi < visibleCount * 24; vi += VOXEL_MS_GROUP_SIZE)
	{
		const uint v_idx = vi / 24;
		const uint local_v = vi % 24;
		const uint face = local_v / 4;

		uint3 coord = shared_coord[v_idx];
		float3 uvw = (coord + 0.5) * GetFrame().vxgi.resolution_rcp;
		float3 center = uvw * 2 - 1;
		center.y *= -1;
		center *= res;

		float3 pos = center + VOXEL_CUBE_CORNERS[local_v];
		pos *= clipmap.voxelSize;
		pos += clipmap.center;

		MSOutput Out;
		Out.pos = mul(g_xTransform, float4(pos, 1));
		Out.col = shared_face_colors[v_idx][face];
		verts[vi] = Out;
	}

	for (uint ti = groupIndex; ti < visibleCount * 12; ti += VOXEL_MS_GROUP_SIZE)
	{
		const uint v_idx = ti / 12;
		const uint local_t = ti % 12;
		const uint face = local_t / 2;
		const uint tri_in_face = local_t & 1u;
		const uint base = v_idx * 24 + face * 4;
		triangles[ti] = tri_in_face == 0 ? uint3(base + 0, base + 1, base + 2) : uint3(base + 3, base + 0, base + 2);
	}
}

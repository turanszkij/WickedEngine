#include "globals.hlsli"

// 6 faces x 4 corners matching outward CW winding (rendered with RSTYPE_BACK):
// Face order matches anisotropic radiance slices / cubemap_to_uv(): +X, -X, +Y, -Y, +Z, -Z
static const float3 VOXEL_FACE_CORNERS[24] = {
	// Face 0: +X
	float3( 1, -1, -1), float3( 1,  1, -1), float3( 1,  1,  1), float3( 1, -1,  1),
	// Face 1: -X
	float3(-1, -1,  1), float3(-1,  1,  1), float3(-1,  1, -1), float3(-1, -1, -1),
	// Face 2: +Y
	float3( 1,  1, -1), float3(-1,  1, -1), float3(-1,  1,  1), float3( 1,  1,  1),
	// Face 3: -Y
	float3(-1, -1, -1), float3( 1, -1, -1), float3( 1, -1,  1), float3(-1, -1,  1),
	// Face 4: +Z
	float3( 1, -1,  1), float3( 1,  1,  1), float3(-1,  1,  1), float3(-1, -1,  1),
	// Face 5: -Z
	float3(-1, -1, -1), float3(-1,  1, -1), float3( 1,  1, -1), float3( 1, -1, -1),
};

static const uint VOXEL_FACE_TRI_INDICES[6] = { 0, 1, 2, 0, 2, 3 };

void main(
	uint vertexID : SV_VertexID,
	uint instanceID : SV_InstanceID,
	out float4 pos : SV_Position,
	out half4 col : COLOR)
{
	pos = 0; // degenerate, culled
	col = 0;

	const uint res = GetFrame().vxgi.resolution;
	uint voxel_index = instanceID;
	uint clipmap_index = (uint)g_xColor.x;

	bool min_clip = false;
	if (clipmap_index == VXGI_CLIPMAP_COUNT)
	{
		min_clip = true;
		const uint voxel_count = res * res * res;
		voxel_index = instanceID % voxel_count;
		clipmap_index = instanceID / voxel_count;
	}

	uint3 coord = unflatten3D(voxel_index, res);
	VoxelClipMap clipmap = GetFrame().vxgi.clipmaps[clipmap_index];

	if (min_clip && clipmap_index > 0)
	{
		float3 P = GetFrame().vxgi.clipmap_to_world((float3(coord) - 0.5) / (float(res) - 2.0), clipmap);
		VoxelClipMap clipmap_below = GetFrame().vxgi.clipmaps[clipmap_index - 1];
		float3 diff = (P - clipmap_below.center) * GetFrame().vxgi.resolution_rcp / clipmap_below.voxelSize;
		float3 uvw_below = diff * float3(0.5f, -0.5f, 0.5f) + 0.5f;
		if (is_saturated(uvw_below))
			return;
	}

	uint3 pixel = coord;
	pixel.y += clipmap_index * res;

	const uint face = vertexID / 6;
	Texture3D<float4> voxels = bindless_textures3D[descriptor_index(GetFrame().vxgi.texture_radiance)];
	float4 color = voxels[pixel + uint3(face * res, 0, 0)];

	if (color.a == 0)
	{
		bool any_visible = false;
		[unroll]
		for (uint f = 0; f < 6; ++f)
		{
			if (f != face && voxels[pixel + uint3(f * res, 0, 0)].a > 0)
			{
				any_visible = true;
			}
		}
		if (!any_visible)
			return;

		// just to avoid invisible cube faces:
		color = float4(0, 0, 0, 1);
	}

	float3 uvw = (float3(coord) + 0.5) * GetFrame().vxgi.resolution_rcp;
	float3 center = uvw * 2 - 1;
	center.y *= -1;
	center *= res;

	const uint corner = VOXEL_FACE_TRI_INDICES[vertexID % 6];
	float3 worldPos = (center + VOXEL_FACE_CORNERS[face * 4 + corner]) * clipmap.voxelSize + clipmap.center;

	pos = mul(g_xTransform, float4(worldPos, 1));
	col = (half4)color;
}

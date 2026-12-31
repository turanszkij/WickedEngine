//#define ENVMAPRENDERING // modified ambient calc
//#define NO_FLAT_AMBIENT
#include "globals.hlsli"
#include "objectHF.hlsli"
#include "voxelHF.hlsli"
#include "volumetricCloudsHF.hlsli"

Texture3D<half4> input_previous_radiance : register(t0);
StructuredBuffer<uint> input_render_atomic : register(t1);
Texture3D<float> input_previous_sdf : register(t2);

RWTexture3D<float4> output_radiance : register(u0);
RWTexture3D<float> output_sdf : register(u1);
RWTexture3D<float> output_sdf_init : register(u2);

static const float VXGI_SDF_INF = 60000.0;

static const float blend_speed = 0.5;
static const float3 aniso_face_normals[6] = {
	float3(1, 0, 0),
	float3(-1, 0, 0),
	float3(0, 1, 0),
	float3(0, -1, 0),
	float3(0, 0, 1),
	float3(0, 0, -1),
};

[numthreads(8, 8, 8)]
void main(uint3 DTid : SV_DispatchThreadID)
{
	float4 aniso_colors[6];

	const uint res = GetFrame().vxgi.resolution;
	VoxelClipMap clipmap = g_xVoxelizer.clipmap;
	bool occupied = false;
	const float3 P = GetFrame().vxgi.clipmap_to_world((DTid + 0.5) * GetFrame().vxgi.resolution_rcp, clipmap);

	// Sync the clipmap slice updated on the previous frame from read -> write double buffer:
	const uint prev_clipmap_index = (g_xVoxelizer.clipmap_index + VXGI_CLIPMAP_COUNT - 1) % VXGI_CLIPMAP_COUNT;
	[branch]
	if (g_xVoxelizer.has_sdf != 0)
	{
		uint3 prev_sdf_coord = DTid;
		prev_sdf_coord.y += prev_clipmap_index * res;
		output_sdf[prev_sdf_coord] = input_previous_sdf[prev_sdf_coord];
	}

	for (uint i = 0; i < 6 + DIFFUSE_CONE_COUNT; ++i)
	{
		uint3 prev_dst = DTid;
		prev_dst.x += i * res;
		prev_dst.y += prev_clipmap_index * res;
		output_radiance[prev_dst] = input_previous_radiance[prev_dst];

		uint3 dst = DTid;
		dst.x += i * res;
		dst.y += g_xVoxelizer.clipmap_index * res;

		half4 radiance = 0;
		if (i < 6)
		{
			uint base = vxgi_atomic_offset(DTid, i, res);
			uint rawWeight = g_xVoxelizer.has_objects != 0 ? input_render_atomic[base + VOXELIZATION_CHANNEL_FRAGMENT_COUNTER] : 0;
			if (rawWeight > 0)
			{
				float weightSum = UnpackVoxelChannel(rawWeight);

				// Accumulate in float precision before normalizing to avoid FP16 overflow on dense voxels:
				float4 baseColor = 0;
				float3 selfRadiance = 0;
				float3 N = 0;
				baseColor.r = UnpackVoxelChannel(input_render_atomic[base + VOXELIZATION_CHANNEL_BASECOLOR_R]);
				baseColor.g = UnpackVoxelChannel(input_render_atomic[base + VOXELIZATION_CHANNEL_BASECOLOR_G]);
				baseColor.b = UnpackVoxelChannel(input_render_atomic[base + VOXELIZATION_CHANNEL_BASECOLOR_B]);
				baseColor.a = UnpackVoxelChannel(input_render_atomic[base + VOXELIZATION_CHANNEL_BASECOLOR_A]);
				baseColor /= weightSum;
				selfRadiance.r = UnpackVoxelChannel(input_render_atomic[base + VOXELIZATION_CHANNEL_SELFRADIANCE_R]);
				selfRadiance.g = UnpackVoxelChannel(input_render_atomic[base + VOXELIZATION_CHANNEL_SELFRADIANCE_G]);
				selfRadiance.b = UnpackVoxelChannel(input_render_atomic[base + VOXELIZATION_CHANNEL_SELFRADIANCE_B]);
				selfRadiance /= weightSum;
				N.x = UnpackVoxelChannel(input_render_atomic[base + VOXELIZATION_CHANNEL_NORMAL_X]);
				N.y = UnpackVoxelChannel(input_render_atomic[base + VOXELIZATION_CHANNEL_NORMAL_Y]);
				N.z = UnpackVoxelChannel(input_render_atomic[base + VOXELIZATION_CHANNEL_NORMAL_Z]);
				N = (N / weightSum) * 2 - 1;
				N = any(N) ? normalize(N) : aniso_face_normals[i];

				radiance = (half4)baseColor;

				// Voxel indirect lighting (self-emitted direct light + emissive was precomputed per sample in vxgi_voxelizeCS):
				half4 trace = ConeTraceDiffuse(input_previous_radiance, P, N, g_xVoxelizer.clipmap_index);
				half3 indirect = trace.rgb + GetAmbient(N) * (1 - trace.a);
				radiance.rgb = (half3)(baseColor.rgb * indirect * 0.95 + selfRadiance);
			}

			if (radiance.a > 0)
			{
				if (any(g_xVoxelizer.offsetfromPrevFrame))
				{
					int3 coord = dst - g_xVoxelizer.offsetfromPrevFrame;
					int aniso_face_start_x = i * GetFrame().vxgi.resolution;
					int aniso_face_end_x = aniso_face_start_x + GetFrame().vxgi.resolution;
					int clipmap_face_start_y = g_xVoxelizer.clipmap_index * GetFrame().vxgi.resolution;
					int clipmap_face_end_y = clipmap_face_start_y + GetFrame().vxgi.resolution;

					if (
						coord.x >= aniso_face_start_x && coord.x < aniso_face_end_x &&
						coord.y >= clipmap_face_start_y && coord.y < clipmap_face_end_y &&
						coord.z >= 0 && coord.z < GetFrame().vxgi.resolution
						)
					{
						radiance = lerp(input_previous_radiance[coord], radiance, blend_speed);
					}
				}
				else
				{
					radiance = lerp(input_previous_radiance[dst], radiance, blend_speed);
				}
			}
			else
			{
				radiance = 0;
			}
			aniso_colors[i] = radiance;

			if (radiance.a > 0)
			{
				occupied = true;
			}
		}
		else
		{
			// precompute cone sampling:
			float3 coneDirection = DIFFUSE_CONE_DIRECTIONS[i - 6];
			float3 aniso_direction = -coneDirection;
			uint3 face_offsets = float3(
				aniso_direction.x > 0 ? 0 : 1,
				aniso_direction.y > 0 ? 2 : 3,
				aniso_direction.z > 0 ? 4 : 5
			);
			float3 direction_weights = abs(coneDirection);
			float4 sam =
				aniso_colors[face_offsets.x] * direction_weights.x +
				aniso_colors[face_offsets.y] * direction_weights.y +
				aniso_colors[face_offsets.z] * direction_weights.z
				;
			radiance = sam;
		}

		output_radiance[dst] = radiance;
	}

	[branch]
	if (g_xVoxelizer.has_sdf != 0)
	{
		if (g_xVoxelizer.has_objects != 0)
		{
			// Seed single-clipmap scratch texture for 3-pass separable exact Euclidean distance transform:
			output_sdf_init[DTid] = occupied ? 0.0 : VXGI_SDF_INF;
		}
		else
		{
			uint3 dst_sdf = DTid;
			dst_sdf.y += g_xVoxelizer.clipmap_index * res;
			output_sdf[dst_sdf] = clipmap.voxelSize * 2.0 * (float)res;
		}
	}
}

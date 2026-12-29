//#define ENVMAPRENDERING // modified ambient calc
//#define NO_FLAT_AMBIENT
#include "globals.hlsli"
#include "objectHF.hlsli"
#include "voxelHF.hlsli"
#include "volumetricCloudsHF.hlsli"

Texture3D<half4> input_previous_radiance : register(t0);
StructuredBuffer<uint> input_render_atomic : register(t1);

RWTexture3D<float4> output_radiance : register(u0);
RWTexture3D<float> output_sdf : register(u1);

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
	VoxelClipMap clipmap = GetFrame().vxgi.clipmaps[g_xVoxelizer.clipmap_index];
	float sdf = clipmap.voxelSize * 2 * res;
	const float3 P = GetFrame().vxgi.clipmap_to_world((DTid + 0.5) * GetFrame().vxgi.resolution_rcp, clipmap);

	for (uint i = 0; i < 6 + DIFFUSE_CONE_COUNT; ++i)
	{
		uint3 dst = DTid;
		dst.x += i * res;
		dst.y += g_xVoxelizer.clipmap_index * res;

		half4 radiance = 0;
		if (i < 6)
		{
			uint base = vxgi_atomic_offset(DTid, i, res);
			uint count = input_render_atomic[base + VOXELIZATION_CHANNEL_FRAGMENT_COUNTER];
			if (count > 0)
			{
				half4 baseColor = 0;
				half3 emissive = 0;
				float3 N = 0;
				baseColor.r = UnpackVoxelChannel(input_render_atomic[base + VOXELIZATION_CHANNEL_BASECOLOR_R]);
				baseColor.g = UnpackVoxelChannel(input_render_atomic[base + VOXELIZATION_CHANNEL_BASECOLOR_G]);
				baseColor.b = UnpackVoxelChannel(input_render_atomic[base + VOXELIZATION_CHANNEL_BASECOLOR_B]);
				baseColor.a = UnpackVoxelChannel(input_render_atomic[base + VOXELIZATION_CHANNEL_BASECOLOR_A]);
				baseColor /= count;
				emissive.r = UnpackVoxelChannel(input_render_atomic[base + VOXELIZATION_CHANNEL_EMISSIVE_R]);
				emissive.g = UnpackVoxelChannel(input_render_atomic[base + VOXELIZATION_CHANNEL_EMISSIVE_G]);
				emissive.b = UnpackVoxelChannel(input_render_atomic[base + VOXELIZATION_CHANNEL_EMISSIVE_B]);
				emissive /= count;
				N.x = UnpackVoxelChannel(input_render_atomic[base + VOXELIZATION_CHANNEL_NORMAL_X]);
				N.y = UnpackVoxelChannel(input_render_atomic[base + VOXELIZATION_CHANNEL_NORMAL_Y]);
				N.z = UnpackVoxelChannel(input_render_atomic[base + VOXELIZATION_CHANNEL_NORMAL_Z]);
				N = (N / count) * 2 - 1;
				N = any(N) ? normalize(N) : aniso_face_normals[i];

				radiance = baseColor;

				// Direct lighting evaluated once per occupied voxel face (avoids per-fragment shading & shadow overdraw):
				Lighting lighting;
				lighting.create(0, 0, 0, 0);

				Surface surface;
				surface.init();
				surface.P = P + N * clipmap.voxelSize; // bias to lit face of voxel to avoid self-shadowing
				surface.N = N;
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

				// Voxel indirect lighting (recursive multi-bounce):
				half4 trace = ConeTraceDiffuse(input_previous_radiance, P, N, g_xVoxelizer.clipmap_index);
				half3 indirect = trace.rgb + GetAmbient(N) * (1 - trace.a);
				radiance.rgb = baseColor.rgb * (lighting.direct.diffuse / PI + indirect * 0.95) + emissive;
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
						radiance = lerp(input_previous_radiance[dst], radiance, blend_speed);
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
				sdf = 0;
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

	uint3 dst_sdf = DTid;
	dst_sdf.y += g_xVoxelizer.clipmap_index * GetFrame().vxgi.resolution;
	output_sdf[dst_sdf] = sdf;
}

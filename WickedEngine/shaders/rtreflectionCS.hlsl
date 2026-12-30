#define RTAPI
#define DISABLE_SOFT_SHADOWMAP
#define DISABLE_TRANSPARENT_SHADOWMAP
#define SURFACE_LOAD_MIPCONE
#define TEXTURE_SLOT_NONUNIFORM

#include "globals.hlsli"
#include "ShaderInterop_Postprocess.h"
#include "raytracingHF.hlsli"
#include "stochasticSSRHF.hlsli"
#include "lightingHF.hlsli"
#include "ShaderInterop_DDGI.h"

PUSHCONSTANT(postprocess, PostProcess);
#include "rtdiffuseHF.hlsli"

RWTexture2D<float4> output_rayIndirectSpecular : register(u0);
RWTexture2D<float4> output_rayDirectionPDF : register(u1);
RWTexture2D<float> output_rayLengths : register(u2);

struct RayPayload
{
	float4 data;
};

[numthreads(8, 4, 1)]
void main(uint2 DTid : SV_DispatchThreadID)
{
	if (any(DTid.xy >= postprocess.resolution))
		return;

	const uint2 samplePixel = GetRaySamplePixel(DTid.xy, rtreflection_downscalefactor);
	const float2 uv = (samplePixel + 0.5f) * GetCamera().internal_resolution_rcp;
	const float depth = texture_depth[samplePixel];
	const float lineardepth = texture_lineardepth[samplePixel];

	const half3 normal_roughness = texture_normal_roughness[samplePixel].rgb;
	const half roughness = normal_roughness.b;

	if (!NeedReflection(roughness, depth, rtreflection_roughness_cutoff))
	{
		output_rayIndirectSpecular[DTid.xy] = 0;
		output_rayDirectionPDF[DTid.xy] = 0;
		output_rayLengths[DTid.xy] = FLT_MAX;
		return;
	}

	const float3 N = decode_normal(normal_roughness.rg);
	float3 P = reconstruct_position(uv, depth);
	// The mirror history tracks pixel centers. Intersect the unjittered
	// camera ray with the tangent plane through the jittered depth sample.
	if (roughness <= 0.05 && !GetCamera().IsOrtho() && any(GetCamera().temporalaa_jitter != 0))
	{
		float2 sampleUV = uv + GetCamera().temporalaa_jitter * float2(0.5, -0.5);
		float3 dir = reconstruct_position(sampleUV, depth) - GetCamera().position;
		float denominator = dot(dir, N);
		// Avoid large offsets along grazing surfaces.
		if (abs(denominator) > 0.1 * length(dir))
		{
			P = GetCamera().position + dir * (dot(P - GetCamera().position, N) / denominator);
		}
	}
	const float3 V = normalize(GetCamera().IsOrtho() ? GetCamera().frustum_corners.screen_to_nearplane(uv) - P : GetCamera().position - P); // ortho support

	// Rotate both dimensions independently to cover the full lobe.
	const float2 xi = frac(texture_bluenoise[DTid.xy % 128].xy +
		(GetFrame().frame_count & 1023u) * float2(0.569840296, 0.754877666));
	const float4 GGX = ReflectionDir_GGX(V, N, roughness, xi);
	const float3 R = GGX.xyz;
	const float PDF = GGX.w;

	RayDesc ray;
	ray.TMin = 0.001;
	ray.TMax = rtreflection_range;
	ray.Origin = P + N * 0.001;
	ray.Direction = normalize(R);

	RayPayload payload;
	payload.data = 0;

	const float minraycone = 0.05;
	RayCone raycone = RayCone::from_spread_angle(pixel_cone_spread_angle_from_image_height(postprocess.resolution.y));
	raycone = raycone.propagate(sqr(max(minraycone, roughness)), lineardepth * GetCamera().z_far);

	float4 additive_dist = float4(0, 0, 0, FLT_MAX);

	wiRayQuery q;
	q.TraceRayInline(
		scene_acceleration_structure,	// RaytracingAccelerationStructure AccelerationStructure
		RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES |
		RAY_FLAG_CULL_BACK_FACING_TRIANGLES, // uint RayFlags
		asuint(postprocess.params1.x),	// uint InstanceInclusionMask
		ray								// RayDesc Ray
	);
	while (q.Proceed())
	{
		PrimitiveID prim;
		prim.init();
		prim.primitiveIndex = q.CandidatePrimitiveIndex();
		prim.instanceIndex = q.CandidateInstanceID();
		prim.subsetIndex = q.CandidateGeometryIndex();

		Surface surface;
		surface.init();
		surface.V = -ray.Direction;
		surface.raycone = raycone;
		surface.hit_depth = q.CandidateTriangleRayT();
		if (!surface.load(prim, q.CandidateTriangleBarycentrics()))
			break;

		float alphatest = clamp(blue_noise(DTid.xy, q.CandidateTriangleRayT()).r, 0, 0.99);

		if (surface.material.IsAdditive())
		{
			additive_dist.xyz += surface.emissiveColor;
			additive_dist.w = min(additive_dist.w, q.CandidateTriangleRayT());
		}
		else if (surface.opacity - alphatest >= 0)
		{
			q.CommitNonOpaqueTriangleHit();
		}
	}

	if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT || additive_dist.w <= q.CommittedRayT())
	{
		payload.data.xyz += max(0, additive_dist.xyz);
	}

	if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
	{
		// miss:
		[branch]
		if (IsStaticSky())
		{
			// We have envmap information in a texture:
			payload.data.xyz += GetStaticSkyColor(q.WorldRayDirection());
		}
		else
		{
			payload.data.xyz += GetDynamicSkyColor(q.WorldRayDirection());
		}
		payload.data.w = FLT_MAX;
	}
	else
	{
		// closest hit:
		PrimitiveID prim;
		prim.init();
		prim.primitiveIndex = q.CommittedPrimitiveIndex();
		prim.instanceIndex = q.CommittedInstanceID();
		prim.subsetIndex = q.CommittedGeometryIndex();

		Surface surface;
		surface.init();
		surface.SetBackface(!q.CommittedTriangleFrontFace());
		surface.V = -ray.Direction;
		surface.raycone = raycone;
		surface.hit_depth = q.CommittedRayT();
		if (!surface.load(prim, q.CommittedTriangleBarycentrics()))
			return;

		surface.pixel = samplePixel;
		surface.screenUV = uv;

		if (surface.material.IsUnlit())
		{
			payload.data.xyz += surface.albedo + surface.emissiveColor;
		}
		else
		{
			// Light sampling:
			surface.P = q.WorldRayOrigin() + q.WorldRayDirection() * q.CommittedRayT();
			surface.V = -q.WorldRayDirection();
			surface.update();

			if (!surface.IsGIApplied())
			{
				float3 ambient = GetAmbient(surface.N);
				surface.gi = lerp(ambient, ambient * surface.sss.rgb, saturate(surface.sss.a) * 0.25);
			}

			Lighting lighting;
			lighting.create(0, 0, surface.gi, 0);

			[loop]
			for (uint iterator = 0; iterator < lights().item_count(); iterator++)
			{
				ShaderEntity light = load_entity(lights().first_item() + iterator);
				if ((light.layerMask & surface.material.layerMask) == 0)
					continue;

				if (light.IsStaticLight())
				{
					continue; // static lights will be skipped (they are used in lightmap baking)
				}

				switch (light.GetType())
				{
				case ENTITY_TYPE_DIRECTIONALLIGHT:
				{
					light_directional(light, surface, lighting);
				}
				break;
				case ENTITY_TYPE_POINTLIGHT:
				{
					light_point(light, surface, lighting);
				}
				break;
				case ENTITY_TYPE_RECTLIGHT:
				{
					light_rect(light, surface, lighting);
				}
				break;
				case ENTITY_TYPE_SPOTLIGHT:
				{
					light_spot(light, surface, lighting);
				}
				break;
				}
			}

			// A secondary hit can be fully enclosed. A global sky sample
			// assumes unoccluded visibility even in a closed room. Use the
			// local irradiance for the wide part of the reflected lobe.
			float visibility = 0;
			float3 env = max(0, EnvironmentReflection_Global(surface));
			[branch]
			if (GetScene().ddgi.probe_buffer >= 0)
			{
				// A nearby hit can be closer than the probe grid can resolve.
				float3 cell = ddgi_cellsize();
				float radius = min(0.25, 0.5 * min(cell.x, min(cell.y, cell.z)));
				visibility = smoothstep(0, max(0.001, radius), q.CommittedRayT());
				lighting.indirect.diffuse = visibility * ddgi_sample_irradiance(surface.P, surface.N, surface.dominant_lightdir, surface.dominant_lightcolor);
				env = lerp(env, lighting.indirect.diffuse * surface.F, smoothstep(0.1, 0.5, surface.roughness));
			}
			lighting.indirect.specular += env;

			float total = meshPower();
			float gloss = 1 - smoothstep(0.2, 0.45, roughness);
			if (gloss > 0 && total > 0 && visibility < 1 && !surface.IsGIApplied())
			{
				RNG rng;
				rng.init(DTid, GetFrame().frame_count ^ 0x9E3779B9u);
				secondaryMeshLighting(surface, total, 1 - visibility, gloss, rng, lighting);
			}

			float4 color = 0;
			ApplyLighting(surface, lighting, color);
			payload.data.xyz += color.rgb;
		}
		payload.data.w = q.CommittedRayT();
	}

	output_rayIndirectSpecular[DTid.xy] = float4(clamp(payload.data.xyz, 0, 64512.0), 1);
	output_rayDirectionPDF[DTid.xy] = float4(R, PDF);
	output_rayLengths[DTid.xy] = payload.data.w;
}

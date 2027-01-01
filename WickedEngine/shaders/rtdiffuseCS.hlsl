#define RTAPI
#define DISABLE_SOFT_SHADOWMAP
#define SURFACE_LOAD_MIPCONE
#define TEXTURE_SLOT_NONUNIFORM

#include "globals.hlsli"
#include "ShaderInterop_Postprocess.h"
#include "raytracingHF.hlsli"
#include "lightingHF.hlsli"
#include "ShaderInterop_SurfelGI.h"
#include "ShaderInterop_DDGI.h"

PUSHCONSTANT(postprocess, PostProcess);
#include "rtdiffuseHF.hlsli"

RWTexture2D<float4> output_rayIndirectDiffuse : register(u0);

[numthreads(8, 4, 1)]
void main(uint2 DTid : SV_DispatchThreadID)
{
	if (any(DTid.xy >= postprocess.resolution))
		return;

	const uint2 samplePixel = DiffuseSamplePixel(DTid.xy, rtdiffuse_downscalefactor, rtdiffuse_frame);
	const float2 uv = (samplePixel + 0.5f) * GetCamera().internal_resolution_rcp;
	const float depth = texture_depth[samplePixel];
	if (depth == 0)
		return;

	const float lineardepth = compute_lineardepth(depth);
	const float3 N = decode_normal(texture_normal_roughness[samplePixel].rg);
	const float3 P = GetCamera().screen_to_world(uv, depth, lineardepth);

	// One cosine-weighted ray per trace pixel. Rotate the blue noise in two
	// independent dimensions so azimuth and elevation don't advance together.
	const float2 xi = frac(texture_bluenoise[DTid.xy % 128].xy +
		(GetFrame().frame_count & 1023u) * float2(0.754877666, 0.569840296));
	const float3 R = mul(hemispherepoint_cos(xi.x, xi.y), get_tangentspace(N));
	float3 radiance = 0;
	float total = meshPower();
	if (total > 0)
	{
		// Visit every stratum in 13 frames. The 8/13 rotation spreads
		// consecutive samples apart and the period is coprime to both
		// the 2x2 and 4x4 pixel patterns. Repeat the proposal sequence,
		// including reservoir selection, but trace visibility every frame.
		const uint sampleIndex = GetFrame().frame_count % 13u;
		RNG rng;
		rng.init(DTid, sampleIndex);
		float3 incident;
		float phase = sampleIndex * (8.0 / 13.0);
		float u = frac(dot(float2(DTid.xy), float2(0.375, 0.6875)) + phase + texture_bluenoise[DTid.xy % 128].z / 16);
		// Cover more of the power distribution per cycle with one shadow ray.
		radiance += meshLighting(P, N, total, 16, u, rng, incident);
	}

	RayDesc ray;
	ray.TMin = 0.001;
	ray.TMax = rtdiffuse_range;
	ray.Origin = P + N * 0.001;
	ray.Direction = normalize(R);

	RayCone raycone = RayCone::from_spread_angle(pixel_cone_spread_angle_from_image_height(postprocess.resolution.y));
	raycone = raycone.propagate(1.0, lineardepth);

	float4 additive_dist = float4(0, 0, 0, FLT_MAX);

	wiRayQuery q;
	q.TraceRayInline(
		scene_acceleration_structure,	// RaytracingAccelerationStructure AccelerationStructure
		RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES | RAY_FLAG_CULL_BACK_FACING_TRIANGLES,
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
		radiance += max(0, additive_dist.xyz);
	}

	if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
	{
		// miss:
		[branch]
		if (GetScene().ddgi.probe_buffer >= 0)
		{
			half3 dominant_lightdir = 0;
			half3 dominant_lightcolor = 0;
			radiance += ddgi_sample_irradiance(P, N, dominant_lightdir, dominant_lightcolor);
		}
		else if ((GetFrame().options & OPTION_BIT_SURFELGI_ENABLED) && asint(postprocess.params0.y) >= 0 && surfel_cellvalid(surfel_cell(P, 0)))
		{
			radiance += bindless_textures[descriptor_index(asint(postprocess.params0.y))][samplePixel].rgb * GetGIBoost();
		}
		else
		{
			radiance += GetAmbient(q.WorldRayDirection());
		}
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

		// Do not count the same emitters again on a cosine-weighted hit.
		if (total > 0 && !surface.material.IsAdditive())
			surface.emissiveColor = 0;
		if (surface.material.IsUnlit())
		{
			radiance += surface.albedo + surface.emissiveColor;
		}
		else
		{
			// Light sampling:
			surface.P = q.WorldRayOrigin() + q.WorldRayDirection() * q.CommittedRayT();
			surface.V = -q.WorldRayDirection();
			surface.update();

			Lighting lighting;
			lighting.create(0, 0, 0, 0);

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

			float probeWeight = 0;

			[branch]
			if (GetScene().ddgi.probe_buffer >= 0)
			{
				// Probes cannot resolve the space between very close surfaces.
				// Limit leakage on the secondary hit only. The direct light
				// estimate already has its own visibility test.
				float3 cell = ddgi_cellsize();
				float radius = min(0.25, 0.5 * min(cell.x, min(cell.y, cell.z)));
				probeWeight = smoothstep(0, max(0.001, radius), q.CommittedRayT());
				lighting.indirect.diffuse = probeWeight * ddgi_sample_irradiance(surface.P, surface.N, surface.dominant_lightdir, surface.dominant_lightcolor);
			}

			if (total > 0 && probeWeight < 1)
			{
				// The bounce direction is independent of the primary light cycle.
				RNG rng;
				rng.init(DTid, ~GetFrame().frame_count);
				secondaryMeshLighting(surface, total, 1 - probeWeight, 1, rng, lighting);
			}

			float4 color = 0;
			ApplyLighting(surface, lighting, color);
			radiance += color.rgb;
		}
	}

	output_rayIndirectDiffuse[DTid.xy] = float4(clamp(radiance, 0, 64512.0), 1);
}

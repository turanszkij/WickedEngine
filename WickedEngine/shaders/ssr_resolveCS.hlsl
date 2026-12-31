#include "globals.hlsli"
#include "brdf.hlsli"
#include "stochasticSSRHF.hlsli"
#include "ShaderInterop_Postprocess.h"

PUSHCONSTANT(postprocess, PostProcess);

Texture2D<float4> texture_rayIndirectSpecular : register(t0);
Texture2D<float4> texture_rayDirectionPDF : register(t1);
Texture2D<float> texture_rayLength : register(t2);

RWTexture2D<float4> texture_resolve : register(u0);
RWTexture2D<float> texture_resolve_variance : register(u1);
RWTexture2D<float> texture_reprojectionDepth : register(u2);

float GetWeight(int2 neighborTracingCoord, float3 V, float3 N, float roughness, float NdotV)
{
	// Sample local pixel information
	float4 rayDirectionPDF = texture_rayDirectionPDF[neighborTracingCoord];
	float3 rayDirection = rayDirectionPDF.rgb;
	float PDF = rayDirectionPDF.a;

	if (all(rayDirection == 0))
		return 0;

	float3 sampleL = normalize(rayDirection);
	float3 sampleH = normalize(sampleL + V);

	float sampleNdotH = saturate(dot(N, sampleH));
	float sampleNdotL = saturate(dot(N, sampleL));
	
	float roughnessBRDF = sqr(clamp(roughness, min_roughness, 1));

	float Vis = V_SmithGGXCorrelated(roughnessBRDF, NdotV, sampleNdotL);
	float D = D_GGX(roughnessBRDF, sampleNdotH, sampleH);
	float localBRDF = Vis * D * sampleNdotL;

	float weight = localBRDF / max(PDF, 0.00001f);

	return weight;
}

// Weighted incremental variance
// https://en.wikipedia.org/wiki/Algorithms_for_calculating_variance
void GetWeightedVariance(float4 sampleColor, float weight, float weightSum, inout float mean, inout float S)
{
	float luminance = Luminance(sampleColor.rgb);
	float oldMean = mean;
	mean += weight / weightSum * (luminance - oldMean);
	S += weight * (luminance - oldMean) * (luminance - mean);
}

[numthreads(POSTPROCESS_BLOCKSIZE, POSTPROCESS_BLOCKSIZE, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
	if (any(DTid.xy >= postprocess.resolution))
		return;

	const uint2 samplePixel = GetRaySamplePixel(DTid.xy, ssr_downscalefactor);
	const float2 uv = (samplePixel + 0.5f) * GetCamera().internal_resolution_rcp;

	const float depth = texture_depth[samplePixel];

	const half3 normal_roughness = texture_normal_roughness[samplePixel].rgb;
	const half roughness = normal_roughness.b;

	if (!NeedReflection(roughness, depth, ssr_roughness_cutoff))
	{
		texture_resolve[DTid.xy] = texture_rayIndirectSpecular[DTid.xy];
		texture_resolve_variance[DTid.xy] = 0.0;
		texture_reprojectionDepth[DTid.xy] = 0.0;
		return;
	}

	// Everything in world space:
	const float3 P = reconstruct_position(uv, depth);
	const float3 N = decode_normal(normal_roughness.rg);
	const float3 V = normalize(GetCamera().frustum_corners.screen_to_nearplane(uv) - P); // ortho support
	const float NdotV = saturate(dot(N, V));

	// Use the central ray to locate the reflected image. A miss in a
	// neighboring pixel must not move this reflection to the far plane.
	float z = compute_lineardepth(depth);
	float hitDistance = min(texture_rayLength[DTid.xy], GetCamera().z_far);
	float viewDistance = length(P - GetCamera().position);
	float virtualDepth = z + hitDistance * (z / max(viewDistance, 1e-5));
	texture_reprojectionDepth[DTid.xy] = compute_inverse_lineardepth(min(virtualDepth, GetCamera().z_far));

	// The mirror branch of ReflectionDir_GGX is deterministic. A spatial
	// filter would soften the image even when every ray is exact.
	if (roughness <= 0.05)
	{
		texture_resolve[DTid.xy] = texture_rayIndirectSpecular[DTid.xy];
		texture_resolve_variance[DTid.xy] = 0;
		return;
	}

	float4 result = 0;
	float weightSum = 0;
	float mean = 0, S = 0;
	float peak = 0, nextPeak = 0;
	float4 strongest = 0;
	float footprint = lerp(0.5, 0.1, smoothstep(0.2, 0.7, roughness));
	// Centered, stable footprint. Only reuse rays from compatible surfaces.
	[loop]
	for (int i = 0; i < 9; ++i)
	{
		int2 offset = int2(i % 3, i / 3) - 1;
		int2 tap = int2(DTid.xy) + offset;
		if (any(uint2(tap) >= postprocess.resolution))
			continue;

		uint2 pixel = GetRaySamplePixel(tap, ssr_downscalefactor);
		float sampleDepth = texture_depth[pixel];
		float3 guide = texture_normal_roughness[pixel].rgb;
		if (!NeedReflection(guide.b, sampleDepth, ssr_roughness_cutoff))
			continue;

		float compatibility = saturate(1 - abs(z - compute_lineardepth(sampleDepth)) / max(0.04 * z, 0.0001));
		compatibility *= saturate(1 - abs(roughness - guide.b) * 8);
		compatibility *= saturate(10 * dot(N, decode_normal(guide.xy)) - 9);
		float weight = GetWeight(tap, V, N, roughness, NdotV);
		// Even the narrowest stochastic lobe needs neighbors to estimate variance.
		if (i != 4)
			weight *= sqr(compatibility) * exp2(-footprint * dot(offset, offset));
		if (weight <= 0 || !isfinite(weight))
			continue;

		float4 color = texture_rayIndirectSpecular[tap];
		float lum = Luminance(color.rgb);
		color.rgb /= 1 + lum;
		nextPeak = max(nextPeak, min(lum, peak));
		if (lum > peak)
		{
			strongest = float4(color.rgb * weight, weight);
			peak = lum;
		}
		result += color * weight;
		weightSum += weight;
		GetWeightedVariance(color, weight, weightSum, mean, S);
	}

	if (weightSum > 0)
	{
		// An isolated bright ray on a rough surface would otherwise be
		// replicated across the entire reconstruction footprint. Preserve
		// coherent highlights, sharp reflections and the sample's hue.
		float limit = 0.025 + 6 * nextPeak;
		float amount = smoothstep(0.25, 0.5, roughness) * saturate(2 * (1 - strongest.a / weightSum));
		float removed = amount * saturate((peak - limit) / max(peak * (1 + limit), 1e-6));
		result.rgb -= strongest.rgb * removed;
		result /= weightSum;
		result.rgb /= max(1e-5, 1 - Luminance(result.rgb));
		texture_resolve[DTid.xy] = clamp(result, 0, 64512.0);
		texture_resolve_variance[DTid.xy] = max(0, S / weightSum);
	}
	else
	{
		texture_resolve[DTid.xy] = texture_rayIndirectSpecular[DTid.xy];
		texture_resolve_variance[DTid.xy] = 0;
	}
}

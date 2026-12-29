#include "globals.hlsli"
#include "stochasticSSRHF.hlsli"
#include "ShaderInterop_Postprocess.h"

PUSHCONSTANT(postprocess, PostProcess);

Texture2D<float4> texture_color_current : register(t0);
Texture2D<float4> texture_color_history : register(t1);
Texture2D<float> texture_variance_current : register(t2);
Texture2D<float> texture_variance_history : register(t3);
Texture2D<float> texture_reprojectionDepth : register(t4);

RWTexture2D<float4> output_color : register(u0);
RWTexture2D<float> output_variance : register(u1);

// Reproject the virtual position behind a glossy surface, fading to
// surface motion for rough reflections. Motion vectors exclude TAA jitter.
float2 ReflectionMotion(float2 uv, float depth, float2 fallback)
{
	float4 p = mul(GetCamera().inverse_view_projection, float4(uv_to_clipspace(uv), depth, 1));
	float4 previous = mul(GetCamera().previous_view_projection, p);
	if (previous.w <= 0 || depth <= 0)
		return fallback;
	float2 delta = previous.xy / previous.w - uv_to_clipspace(uv);
	delta -= GetCamera().temporalaa_jitter_prev - GetCamera().temporalaa_jitter;
	return delta * float2(0.5, -0.5);
}

[numthreads(POSTPROCESS_BLOCKSIZE, POSTPROCESS_BLOCKSIZE, 1)]
void main(uint3 Gid : SV_GroupID, uint3 GTid : SV_GroupThreadID, uint3 DTid : SV_DispatchThreadID)
{
	if (any(DTid.xy >= postprocess.resolution))
		return;

	const uint2 samplePixel = GetRaySamplePixel(DTid.xy, ssr_downscalefactor);
	if ((uint) ssr_frame == 0)
	{
		output_color[DTid.xy] = texture_color_current[DTid.xy];
		output_variance[DTid.xy] = texture_variance_current[DTid.xy];
		return;
	}

	const float depth = texture_depth[samplePixel];
	const half roughness = texture_normal_roughness[samplePixel].b;

	if (!NeedReflection(roughness, depth, ssr_roughness_cutoff))
	{
		output_color[DTid.xy] = texture_color_current[DTid.xy];
		output_variance[DTid.xy] = 0.0;
		return;
	}

	float4 current = texture_color_current[DTid.xy];
	float variance = texture_variance_current[DTid.xy];
	float2 uv = (samplePixel + 0.5) * GetCamera().internal_resolution_rcp;
	float2 velocity = texture_velocity[samplePixel];
	float2 reflected = ReflectionMotion(uv, texture_reprojectionDepth[DTid.xy], velocity);
	float2 motion = lerp(reflected, velocity, smoothstep(0.05, 0.4, roughness));
	float2 pixelMotion = motion * GetInternalResolution() / ssr_downscalefactor;
	float2 prevCoord = DTid.xy + pixelMotion;
	float3 P = reconstruct_position(uv, depth);
	float prevZ = mul(GetCamera().previous_view, float4(P, 1)).z;
	float4 history = 0;
	float oldVariance = 0, confidence = 0;
	if (prevZ > 0 && all(prevCoord >= -0.5) && all(prevCoord < postprocess.resolution - 0.5))
	{
		int2 base = int2(floor(prevCoord));
		float2 fraction = frac(prevCoord);
		// Reject disoccluded taps before interpolating history.
		[unroll]
		for (int i = 0; i < 4; ++i)
		{
			int2 offset = int2(i & 1, i >> 1);
			int2 tap = base + offset;
			if (any(uint2(tap) >= postprocess.resolution))
				continue;

			float2 weights = lerp(1 - fraction, fraction, float2(offset));
			uint2 pixel = GetRaySamplePixel(tap, ssr_downscalefactor);
			float oldDepth = texture_depth_history[pixel];
			float weight = weights.x * weights.y;
			weight *= oldDepth > 0 ? saturate(1 - abs(compute_lineardepth(oldDepth) - prevZ) / max(0.04 * prevZ, 0.0001)) : 0;
			history += texture_color_history[tap] * weight;
			oldVariance += texture_variance_history[tap] * weight;
			confidence += weight;
		}
	}
	if (confidence > 0.05)
	{
		history /= confidence;
		oldVariance /= confidence;
		float4 mean = 0, second = 0;
		float4 adjacent = 0;
		[unroll]
		for (int j = 0; j < 9; ++j)
		{
			int2 tap = int2(DTid.xy) + int2(j % 3, j / 3) - 1;
			float4 color = texture_color_current[clamp(tap, 0, int2(postprocess.resolution) - 1)];
			if ((j & 1) != 0)
				adjacent += color;
			mean += color;
			second += color * color;
		}
		mean /= 9;
		float gloss = 1 - smoothstep(0.05, 0.3, roughness);
		float moving = saturate(length(pixelMotion) * 0.5);
		float4 extent = sqrt(max(0, second / 9 - mean * mean)) * lerp(2.0, 1.0, moving);
		// A single frame can contain no samples of a nearby emitter.
		// Preserve the expected noise range of rough reflections.
		float sigma = sqrt(max(0, oldVariance + variance));
		extent.rgb = max(extent.rgb, (1 - gloss) * sigma * (1 - 0.6 * moving));
		history = clamp(history, mean - extent, mean + extent);
		// Even a perfect mirror contains subpixel edges. Accumulate while
		// static, but reject stale high-contrast detail on animated hits.
		// Limit the subpixel step at moving mirror edges with a compact
		// cross filter. Only filter where the four neighbors are valid.
		if (roughness <= 0.05 && ssr_downscalefactor == 1 && adjacent.a >= 3.99)
			current.rgb = lerp(current.rgb, adjacent.rgb * 0.25, 0.4);
		float delta = abs(Luminance(current.rgb) - Luminance(history.rgb));
		float change = saturate(delta / (0.05 + Luminance(current.rgb) + Luminance(history.rgb)));
		float mirrorResponse = lerp(0.90, 0.12, max(moving, smoothstep(0.1, 0.8, change)));
		// Reduce lag on low-variance glossy surfaces.
		float roughResponse = lerp(0.88, 0.97, saturate(8 * sigma));
		float response = lerp(roughResponse - 0.1 * moving, mirrorResponse, gloss);
		// A trace texel can cover many new pixels when approaching a
		// surface. Weight its history by the fraction of the old footprint
		// still represented by this pixel, before it magnifies a noisy ray.
		float area = GetCamera().IsOrtho() ? 1 : sqr(saturate(compute_lineardepth(depth) / prevZ));
		response *= saturate(confidence * 2) * lerp(area, 1, gloss);
		current = lerp(current, history, response);
		variance = lerp(variance, oldVariance, response);
	}
	output_color[DTid.xy] = max(0, current);
	output_variance[DTid.xy] = max(0, variance);
}

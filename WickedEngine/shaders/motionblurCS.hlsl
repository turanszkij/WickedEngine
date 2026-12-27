#include "globals.hlsli"
#include "ShaderInterop_Postprocess.h"

PUSHCONSTANT(postprocess, PostProcess);

// Implementation based on Jorge Jimenez Siggraph 2014 Next Generation Post Processing in Call of Duty Advanced Warfare

//#define DEBUG_TILING

Texture2D<float4> input : register(t0);
Texture2D<float2> neighborhoodmax : register(t1);

#if defined(MOTIONBLUR_EARLYEXIT)
StructuredBuffer<uint> tiles : register(t2);
#elif defined(MOTIONBLUR_CHEAP)
StructuredBuffer<uint> tiles : register(t3);
#else
StructuredBuffer<uint> tiles : register(t4);
#endif // MOTIONBLUR_EARLYEXIT

RWTexture2D<float4> output : register(u0);

inline float2 DepthCmp(in float centerDepth, in float sampleDepth, in float depthScale)
{
	return saturate(0.5f + float2(depthScale, -depthScale) * (sampleDepth - centerDepth));
}

inline float2 SpreadCmp(in float offsetLen, in float2 spreadLen, in float pixelToSampleUnitsScale)
{
	return saturate(pixelToSampleUnitsScale * spreadLen - offsetLen + 1.0f);
}

inline float2 velocity_to_pixels(in float2 velocity_uv)
{
	return velocity_uv * float2(postprocess.resolution) * motionblur_strength;
}

inline float SampleWeight(
	in float centerDepth, in float sampleDepth, 
	in float offsetLen, in float centerSpreadLen, in float sampleSpreadLen, 
	in float pixelToSampleUnitsScale, in float depthScale
)
{
	const float2 depthCmp = DepthCmp(centerDepth, sampleDepth, depthScale);
	const float2 spreadCmp = SpreadCmp(offsetLen, float2(centerSpreadLen, sampleSpreadLen), pixelToSampleUnitsScale);
	return dot(depthCmp, spreadCmp);
}

[numthreads(POSTPROCESS_BLOCKSIZE * POSTPROCESS_BLOCKSIZE, 1, 1)]
void main(uint3 Gid : SV_GroupID, uint3 GTid : SV_GroupThreadID)
{
	const uint tile_replicate = sqr(MOTIONBLUR_TILESIZE / POSTPROCESS_BLOCKSIZE);
	const uint tile_idx = Gid.x / tile_replicate;
	const uint tile_packed = tiles[tile_idx];
	const uint2 tile = uint2(tile_packed & 0xFFFF, (tile_packed >> 16) & 0xFFFF);
	const uint subtile_idx = Gid.x % tile_replicate;
	const uint2 subtile = unflatten2D(subtile_idx, MOTIONBLUR_TILESIZE / POSTPROCESS_BLOCKSIZE);
	const uint2 subtile_upperleft = tile * MOTIONBLUR_TILESIZE + subtile * POSTPROCESS_BLOCKSIZE;
	const uint2 pixel = subtile_upperleft + unflatten2D(GTid.x, POSTPROCESS_BLOCKSIZE);
	const float2 uv = (pixel + 0.5f) * postprocess.resolution_rcp;
	if (!GetCamera().is_uv_inside_scissor(uv))
		return;

	float4 color;

#ifdef MOTIONBLUR_EARLYEXIT
	color = input[pixel];

#else

	const float4 center_color = input[pixel];

	const float2 center_velocity = velocity_to_pixels(texture_velocity.SampleLevel(sampler_point_clamp, uv, 0).xy);
	const float center_velocity_magnitude = length(center_velocity);

	const float jitter = blue_noise(pixel).x;

#ifdef MOTIONBLUR_CHEAP
	const float2 blur_velocity = center_velocity;
	const float blur_velocity_magnitude = center_velocity_magnitude;
#else
	uint2 tile_dim;
	neighborhoodmax.GetDimensions(tile_dim.x, tile_dim.y);
	int2 dithered_tile = int2((float2(pixel) + (dither(pixel) - 0.5) * 16.0) / float(MOTIONBLUR_TILESIZE));
	dithered_tile = clamp(dithered_tile, int2(0, 0), int2(tile_dim) - 1);
	const float2 blur_velocity = neighborhoodmax[dithered_tile];
	const float blur_velocity_magnitude = length(blur_velocity);
#endif // MOTIONBLUR_CHEAP

	if (blur_velocity_magnitude < 0.5f)
	{
		color = center_color;
	}
	else
	{
		const uint num_pairs = 8;
		const float half_blur_px = 0.5 * blur_velocity_magnitude;
		const float2 half_blur_uv = 0.5 * blur_velocity * postprocess.resolution_rcp;

#ifndef MOTIONBLUR_CHEAP
		const float center_depth = texture_lineardepth.SampleLevel(sampler_point_clamp, uv, 0);
		const float pixel_to_sample_scale = float(num_pairs) / half_blur_px;
		const float center_spread = 0.5 * center_velocity_magnitude;
		const float depth_scale = GetCamera().z_far;
#endif // MOTIONBLUR_CHEAP

		float4 sum = 0;
		[unroll]
		for (uint i = 0; i < num_pairs; ++i)
		{
			const float offset_sample = float(i) + jitter;
			const float t = offset_sample / float(num_pairs);
			const float2 offset_uv = t * half_blur_uv;

			const float2 uv1 = GetCamera().clamp_uv_to_scissor(uv - offset_uv);
			const float2 uv2 = GetCamera().clamp_uv_to_scissor(uv + offset_uv);

			const float3 color1 = input.SampleLevel(sampler_linear_clamp, uv1, 0).rgb;
			const float3 color2 = input.SampleLevel(sampler_linear_clamp, uv2, 0).rgb;

#ifdef MOTIONBLUR_CHEAP
			sum += float4(color1, 1);
			sum += float4(color2, 1);
#else
			const float depth1 = texture_lineardepth.SampleLevel(sampler_point_clamp, uv1, 0);
			const float spread1 = 0.5 * length(velocity_to_pixels(texture_velocity.SampleLevel(sampler_point_clamp, uv1, 0).xy));

			const float depth2 = texture_lineardepth.SampleLevel(sampler_point_clamp, uv2, 0);
			const float spread2 = 0.5 * length(velocity_to_pixels(texture_velocity.SampleLevel(sampler_point_clamp, uv2, 0).xy));

			float weight1 = SampleWeight(center_depth, depth1, offset_sample, center_spread, spread1, pixel_to_sample_scale, depth_scale);
			float weight2 = SampleWeight(center_depth, depth2, offset_sample, center_spread, spread2, pixel_to_sample_scale, depth_scale);

			bool2 mirror = bool2(depth1 > depth2, spread2 > spread1);
			weight1 = all(mirror) ? weight2 : weight1;
			weight2 = any(mirror) ? weight2 : weight1;

			sum += weight1 * float4(color1, 1);
			sum += weight2 * float4(color2, 1);
#endif // MOTIONBLUR_CHEAP
		}
		sum /= float(num_pairs * 2);

		color.rgb = sum.rgb + (1.0 - sum.w) * center_color.rgb;
		color.a = center_color.a;
	}

	//color = float4(sum.www, 1);
	//color = float4(blur_velocity * 0.1, 0, 1);

#endif // MOTIONBLUR_EARLYEXIT


#ifdef DEBUG_TILING
#if defined(MOTIONBLUR_EARLYEXIT)
	color *= float4(0, 0, 1, 1);
#elif defined(MOTIONBLUR_CHEAP)
	color *= float4(0, 1, 0, 1);
#else
	color *= float4(1, 0, 0, 1);
#endif // MOTIONBLUR_EARLYEXIT
#endif // DEBUG_TILING

	output[pixel] = color;
}

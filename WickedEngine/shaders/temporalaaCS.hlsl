#include "globals.hlsli"
#include "ShaderInterop_Postprocess.h"
#include "reflectionMotionHF.hlsli"

PUSHCONSTANT(postprocess, PostProcess);

Texture2D<float3> input_current : register(t0);
Texture2D<float4> input_history : register(t1);
Texture2D<float> reflection_depth : register(t2);
Texture2D<float> object_motion_history : register(t3);

RWTexture2D<float3> output : register(u0);
RWTexture2D<unorm float> object_motion : register(u1);

static const int THREADCOUNT = POSTPROCESS_BLOCKSIZE;
static const int TILE_BORDER = 1;
static const int TILE_SIZE = TILE_BORDER + THREADCOUNT + TILE_BORDER;
groupshared uint2 tile_cache[TILE_SIZE*TILE_SIZE];

inline uint coord_to_cache(int2 coord)
{
	return flatten2D(clamp(coord, 0, TILE_SIZE - 1), TILE_SIZE);
}

[numthreads(THREADCOUNT, THREADCOUNT, 1)]
void main(uint3 DTid : SV_DispatchThreadID, uint3 GTid : SV_GroupThreadID, uint3 Gid : SV_GroupID, uint groupIndex : SV_GroupIndex)
{
	// preload grid cache:
	const int2 tile_upperleft = Gid.xy * THREADCOUNT - TILE_BORDER;
	for(uint y = GTid.y * 2; y < TILE_SIZE; y += THREADCOUNT * 2)
	for(uint x = GTid.x * 2; x < TILE_SIZE; x += THREADCOUNT * 2)
	{
		const int2 pixel = tile_upperleft + int2(x, y);
		const float2 uv = (pixel + 1.0) * postprocess.resolution_rcp;
		const half4 dddd = texture_lineardepth.GatherRed(sampler_linear_clamp, uv);
		const half4 rrrr = input_current.GatherRed(sampler_linear_clamp, uv);
		const half4 gggg = input_current.GatherGreen(sampler_linear_clamp, uv);
		const half4 bbbb = input_current.GatherBlue(sampler_linear_clamp, uv);
		const uint t = coord_to_cache(int2(x, y));
		tile_cache[t] = pack_half4(half4(rrrr.w, gggg.w, bbbb.w, dddd.w));
		tile_cache[t + 1] = pack_half4(half4(rrrr.z, gggg.z, bbbb.z, dddd.z));
		tile_cache[t + TILE_SIZE] = pack_half4(half4(rrrr.x, gggg.x, bbbb.x, dddd.x));
		tile_cache[t + TILE_SIZE + 1] = pack_half4(half4(rrrr.y, gggg.y, bbbb.y, dddd.y));
	}
	GroupMemoryBarrierWithGroupSync();
	
	const float2 uv = (DTid.xy + 0.5) * postprocess.resolution_rcp;
	if (any(DTid.xy >= postprocess.resolution))
		return;

	// Work in bounded color space. Keep the arithmetic in float so bright
	// samples survive the inverse transform even when native FP16 is used.
	float3 neighborhoodMin = 1, neighborhoodMax = 0;
	float3 mean = 0, second = 0, current = 0, adjacent = 0;
	const float2 jitter = GetCamera().temporalaa_jitter * float2(0.5, -0.5) * postprocess.resolution;
	float3 centered = 0;
	const float3 lumaWeights = float3(0.2126, 0.7152, 0.0722);
	float neighborPeak = 0, secondPeak = 0;
	float bestDepth = 1;
	float farthestDepth = 0;
	const int2 pixel_local = TILE_BORDER + GTid.xy;

	// Search for best velocity and compute color clamping range in 3x3 neighborhood:
	int2 bestOffset = 0;
	for (int y = -TILE_BORDER; y <= TILE_BORDER; ++y)
	for (int x = -TILE_BORDER; x <= TILE_BORDER; ++x)
	{
		const int2 offset = int2(x, y);
		const uint t = coord_to_cache(pixel_local + int2(x, y));

		const half4 neighbor = unpack_half4(tile_cache[t]);
		float3 color = tonemap(max(0.0, float3(neighbor.xyz)));
		float2 tent = saturate(1 - abs(float2(offset) - jitter));
		centered += color * tent.x * tent.y;
		neighborhoodMin = min(neighborhoodMin, color);
		neighborhoodMax = max(neighborhoodMax, color);
		mean += color;
		second += color * color;
		if (abs(x) + abs(y) == 1)
			adjacent += color;
		if (x == 0 && y == 0)
		{
			current = color;
		}
		else
		{
			float luma = dot(color, lumaWeights);
			secondPeak = max(secondPeak, min(neighborPeak, luma));
			neighborPeak = max(neighborPeak, luma);
		}

		const half depth = neighbor.w;
		farthestDepth = max(farthestDepth, depth);
		if (depth < bestDepth)
		{
			bestDepth = depth;
			bestOffset = offset;
		}
	}
	int2 limit = int2(postprocess.resolution) - 1;
	int2 velocityPixel = clamp(int2(DTid.xy) + bestOffset, 0, limit);
	float2 velocity = texture_velocity[velocityPixel].xy;

	// Use the nearest surface and its own depth, before substituting reflection
	// motion. The 3x3 search covers the entire 2x2 block and dilates thin edges.
	if (all((DTid.xy & 1) == 0))
	{
		float2 sampleUV = (velocityPixel + 0.5) * postprocess.resolution_rcp;
		float2 cameraVelocity = ReflectionMotion(sampleUV, texture_depth[velocityPixel], velocity);
		float objectSpeed = length((velocity - cameraVelocity) * postprocess.resolution);
		object_motion[DTid.xy / 2] = smoothstep(0.5, 2.0, objectSpeed);
	}

	// Use virtual motion for sharp reflections away from silhouettes.
	// Moving reflectors still need their own surface velocity.
	float mirror = 0;
	if (GetCamera().texture_gi_specular_index >= 0 && GetCamera().texture_normal_roughness_index >= 0)
	{
		float gloss = 1 - smoothstep(0.05, 0.2, texture_normal_roughness[DTid.xy].b);
		if (gloss > 0)
			mirror = gloss * bindless_textures_half4[descriptor_index(GetCamera().texture_gi_specular_index)][DTid.xy].a;
	}
	float2 surfaceVelocity = velocity;
	float reflectionWeight = 0;
	float depth = texture_depth[DTid.xy];
	if (postprocess.params0.y > 0 && mirror > 0 && depth > 0)
	{
		float2 reflected = ReflectionMotion(uv, reflection_depth[DTid.xy], velocity);
		float2 cameraMotion = ReflectionMotion(uv, depth, velocity);
		float movingSurface = length((cameraMotion - velocity) * postprocess.resolution);
		float edge = (farthestDepth - bestDepth) / max(bestDepth, 1e-6);
		reflectionWeight = mirror * (1 - smoothstep(0.25, 1.0, movingSurface)) * (1 - smoothstep(0.01, 0.05, edge));
		velocity = lerp(velocity, reflected, reflectionWeight);
	}
	float2 prevUV = GetCamera().clamp_uv_to_scissor(uv + velocity);
	float speed = length(velocity * postprocess.resolution);
	float moving = saturate(speed);

	// Interpolate history without accumulating bilinear blur on slow pans.
	// Limit cubic ringing around HDR highlights with the linear estimate.
	float3 linearHistory = input_history.SampleLevel(sampler_linear_clamp, prevUV, 0).rgb;
	float3 cubic = SampleTextureCatmullRom(input_history, sampler_linear_clamp, prevUV).rgb;
	// Avoid sharpening noise in smooth gradients or ringing across silhouettes.
	float range = dot(neighborhoodMax - neighborhoodMin, lumaWeights);
	float contrastRange = range / (0.05 + dot(mean / 9, lumaWeights));
	float detailWeight = moving * smoothstep(0.08, 0.35, contrastRange) * (1 - smoothstep(1.0, 2.0, contrastRange));
	float3 history = tonemap(lerp(linearHistory, clamp(cubic, linearHistory * 0.75, linearHistory * 1.25), 0.58 + 0.25 * detailWeight));
	if (speed < 0.001)
		history = tonemap(input_history[DTid.xy].rgb);

	mean /= 9;
	float3 sigma = sqrt(max(0, second / 9 - mean * mean));
	float3 extent = sigma * lerp(2.0, 1.4, moving);
	float3 low = min(current, max(neighborhoodMin, mean - extent));
	float3 high = max(current, min(neighborhoodMax, mean + extent));
	// Tolerate quantization and Monte Carlo noise on flat surfaces.
	float3 padding = min(0.012, sigma * 0.5 + 0.002 * (1 - moving));
	padding *= 1 - mirror;
	history = clamp(history, max(0, low - padding), min(0.9999847, high + padding));

	// A smooth response avoids restarting accumulation at each integer
	// pixel velocity. Revalidate depth in the previous camera's view.
	// React to coherent shading changes on a surface faster than
	// to alternating coverage on a high-contrast silhouette.
	float3 contrast = sigma / clamp(mean, 0.01, 0.15);
	float flatness = 1 - smoothstep(0.10, 0.35, max(contrast.r, max(contrast.g, contrast.b)));
	// Distinguish quantization noise from a lighting change. A shadow
	// can move over a stationary surface with no motion vector.
	float3 relativeChange = abs(current - history) / max(max(current, history), 0.001);
	float change = smoothstep(0.015, 0.05, dot(relativeChange, float3(0.25, 0.5, 0.25)));
	float response = lerp(lerp(0.019, lerp(0.07, 0.2, change), flatness), 0.060 + 0.018 * detailWeight * (1 - flatness), moving);
	response = max(response, mirror * lerp(0.06, 0.18, moving));
	if (depth > 0)
	{
		float3 P = reconstruct_position(uv, depth);
		float expected = mul(GetCamera().previous_view, float4(P, 1)).z;
		// Validate depth at the surface position, even when color tracks the reflected hit.
		float2 prevDepthUV = GetCamera().clamp_uv_to_scissor(uv + surfaceVelocity) +
			(GetCamera().temporalaa_jitter_prev - GetCamera().temporalaa_jitter) * float2(0.5, -0.5);
		// Cover the cubic history footprint, including mixed edge pixels.
		float4 tl = texture_depth_history.GatherRed(sampler_point_clamp, prevDepthUV, int2(-1, -1));
		float4 tr = texture_depth_history.GatherRed(sampler_point_clamp, prevDepthUV, int2(1, -1));
		float4 bl = texture_depth_history.GatherRed(sampler_point_clamp, prevDepthUV, int2(-1, 1));
		float4 br = texture_depth_history.GatherRed(sampler_point_clamp, prevDepthUV, int2(1, 1));
		float4 depths = float4(bl.z, br.w, tr.x, tl.y);
		float4 previous = float4(compute_lineardepth(depths.x), compute_lineardepth(depths.y),
			compute_lineardepth(depths.z), compute_lineardepth(depths.w));
		float4 errors = abs(previous - expected);
		float relativeError = min(min(errors.x, errors.y), min(errors.z, errors.w)) / max(0.001, expected);
		// Subpixel jitter changes coverage even at zero velocity. A previous
		// foreground depth outside the current footprint indicates a newly
		// exposed pixel. Keep history where the same edge is still present.
		float prior = compute_lineardepth(texture_depth_history[DTid.xy]);
		float separation = max(bestDepth * GetCamera().z_far - prior, prior - farthestDepth * GetCamera().z_far);
		float uncovered = smoothstep(0.01, 0.04, separation / max(0.001, expected));
		float disocclusion = lerp(uncovered, smoothstep(0.06, 0.3, relativeError), moving);
		// If the old surface was closer, require a matching current
		// layer before retaining history across a stationary silhouette.
		if (prior < expected * 0.99 && moving < 1)
		{
			float nearestError = 1;
			[unroll]
			for (int i = 0; i < 9; ++i)
			{
				uint idx = coord_to_cache(pixel_local + int2(i % 3, i / 3) - 1);
				float z = unpack_half4(tile_cache[idx]).w * GetCamera().z_far;
				nearestError = min(nearestError, abs(z - prior) / max(prior, 0.001));
			}
			disocclusion = max(disocclusion, (1 - moving) * smoothstep(0.01, 0.04, nearestError));
		}
		// A subpixel edge can change coverage while both depth layers
		// remain present. Give the reprojected silhouette some history.
		float edge = smoothstep(0.01, 0.06, (farthestDepth - bestDepth) * GetCamera().z_far / max(expected, 0.001));
		response = lerp(response, 1, disocclusion * (1 - lerp(0.85, 0.65, moving) * edge * (1 - flatness)));
		// Jitter alone can put a foreground tap inside the cubic footprint.
		// Only test for close disocclusions where an object was moving last frame.
		float2 motionUV = (prevDepthUV * postprocess.resolution + 0.5) / ((postprocess.resolution + 1u) & ~1u);
		float4 mask = object_motion_history.GatherRed(sampler_point_clamp, motionUV);
		float wasMoving = max(max(mask.x, mask.y), max(mask.z, mask.w));
		float front = expected - 2 * max(0, compute_lineardepth(depth) - bestDepth * GetCamera().z_far);
		float4 footprint = max(max(tl, tr), max(bl, br));
		float nearest = compute_lineardepth(max(max(footprint.x, footprint.y), max(footprint.z, footprint.w)));
		float exposed = smoothstep(0.0005, 0.002, (front - nearest) / max(expected, 0.001));
		float2 cameraVelocity = ReflectionMotion(uv, depth, surfaceVelocity);
		float deviation = length((surfaceVelocity - cameraVelocity) * postprocess.resolution);
		exposed *= wasMoving * (1 - smoothstep(0.5, 1.5, deviation)) * (1 - edge);
		response = max(response, exposed);
		centered = lerp(centered, mean, 0.55 * exposed);
	}
	if (!is_saturated(uv + velocity))
		response = 1;

	// A specular point can have no matching velocity on a transparent
	// surface. Reduce its reconstruction weight only if neither the
	// neighborhood nor reprojected history supports the peak.
	float peak = dot(current, lumaWeights);
	// A pair of bright samples may come from the same unresolved
	// highlight. Use the second neighbor if history cannot confirm it.
	float support = max(secondPeak, dot(history, lumaWeights));
	// Test the excess relative to local radiance. An absolute threshold
	// lets single-sample highlights survive on dark surfaces.
	float isolated = saturate(1 - (1.2 * support + 0.00035) / max(peak, 1e-6));

	// The mirror ray was already centered in the reflection pass.
	float3 reconstructed = lerp(lerp(current, adjacent * 0.25, 0.3), centered, moving * (1 - reflectionWeight));
	current = lerp(current, reconstructed, max(response, moving * lerp(0.66, 0.45, detailWeight)));
	// Compensate for subpixel reconstruction within the measured bounds.
	float3 detail = current - adjacent * 0.25;
	current = clamp(current + detail * (0.125 * (1 - response)), neighborhoodMin, neighborhoodMax);
	// Limit the whole sample rather than clipping color channels.
	// Retain a small contribution to let persistent points converge.
	current *= 1 - isolated * 0.95;
	float3 resolved = lerp(history, current, response);
	// Do not lose changes smaller than one step of R11G11B10 history.
	float3 value = clamp(inverse_tonemap(resolved), 0, 64512.0);
	float3 base = asfloat(asuint(max(value, 0.00006103515625)) & 0x7f800000u);
	float3 stepSize = base * float3(1.0 / 64, 1.0 / 64, 1.0 / 32);
	// At rest a one-step round trip in the packed history shows up as
	// shimmer on smooth surfaces. Suppress sub-step flips only when the
	// new estimate and history already agree to within a quantization step.
	float3 agreement = saturate(1 - abs(inverse_tonemap(current) - linearHistory) / stepSize);
	float3 noise = lerp(blue_noise(DTid.xy).www, 0.5, agreement * (1 - moving));
	output[DTid.xy] = floor(value / stepSize + noise) * stepSize;
}

#include "rtdiffuseHF.hlsli"

PUSHCONSTANT(postprocess, PostProcess);

Texture2D<float4> texture_color_current : register(t0);
Texture2D<float4> texture_color_history : register(t1);
Texture2D<float> texture_variance_current : register(t2);
Texture2D<uint> texture_metadata_history : register(t3);

RWTexture2D<float4> output_color : register(u0);
RWTexture2D<uint> output_metadata : register(u1);

// Seed an uncovered surface from this frame's spatial estimates before it
// enters history. A later blur cannot prevent a noisy first frame from
// following the surface as the camera moves.
float3 SeedDiffuseHistory(uint2 coord, float3 P, float3 N, float z, float3 current)
{
	// Cover the same disk with a sparse spiral. Scale the center weight
	// with the sample density so the first noisy ray cannot dominate.
	const uint count = 32;
	float4 sum = float4(current, 1) * 0.3;
	// Rotate the sampling pattern between frames and adjacent pixels.
	float2 direction;
	float angle = frac(texture_bluenoise[coord % 128].w + GetFrame().blue_noise_phase);
	sincos(2 * PI * angle, direction.y, direction.x);
	[loop]
	for (uint i = 0; i < count; ++i)
	{
		float r = sqrt((i + 0.5) / count);
		direction = float2(-0.73736888 * direction.x - 0.67549029 * direction.y,
			0.67549029 * direction.x - 0.73736888 * direction.y);
		int2 tap = int2(coord) + int2(round(direction * (r * 68.0)));
		if (any(uint2(tap) >= postprocess.resolution))
			continue;
		uint2 pixel = DiffuseSamplePixel(tap, rtdiffuse_downscalefactor, rtdiffuse_frame);
		float depth = texture_depth[pixel];
		if (depth == 0)
			continue;
		float3 n = decode_normal(texture_normal_roughness[pixel].xy);
		float2 uv = (pixel + 0.5) * GetCamera().internal_resolution_rcp;
		float3 Q = GetCamera().screen_to_world(uv, depth, compute_lineardepth(depth));
		float3 v = Q - P;
		float plane = max(abs(dot(v, N)), abs(dot(v, n)));
		// Allow normal map variation on the same plane but reject nearby layers.
		float w = exp2(-sqr(plane / max(0.005 * z, 1e-5))) * saturate(10 * dot(n, N) - 9);
		w *= saturate(1 - 4 * dot(v, v) / max(z * z, 1e-8));
		w = w * w * exp2(-1.25 * r * r);
		sum += float4(texture_color_current[tap].rgb, 1) * w;
	}
	return sum.rgb / sum.a;
}

[numthreads(POSTPROCESS_BLOCKSIZE, POSTPROCESS_BLOCKSIZE, 1)]
void main(uint2 DTid : SV_DispatchThreadID)
{
	if (any(DTid >= postprocess.resolution))
		return;

	const uint2 pixel = DiffuseSamplePixel(DTid, rtdiffuse_downscalefactor, rtdiffuse_frame);
	const float depth = texture_depth[pixel];
	if (depth == 0)
	{
		output_color[DTid] = 0;
		output_metadata[DTid] = 0;
		return;
	}

	const float2 normal = texture_normal_roughness[pixel].xy;
	const float3 N = decode_normal(normal);
	const float viewDepth = compute_lineardepth(depth);
	float3 current = texture_color_current[DTid].rgb;
	float variance = texture_variance_current[DTid];
	float4 history = 0;
	float confidence = 0;
	float response = 1;
	uint age = 1;

	// Velocity excludes projection jitter. Accumulate at the block center so
	// rotating the sample pattern does not blur static history every frame.
	const float2 motion = texture_velocity[pixel] * GetInternalResolution() / rtdiffuse_downscalefactor;
	const float2 prevCoord = float2(DTid) + motion;
	const float2 uv = (pixel + 0.5) * GetCamera().internal_resolution_rcp;
	const float3 P = GetCamera().screen_to_world(uv, depth, viewDepth);
	const float prevDepth = mul(GetCamera().previous_view, float4(P, 1)).z;

	if (rtdiffuse_frame > 0 && prevDepth > 0 && all(prevCoord >= -0.5) && all(prevCoord < postprocess.resolution - 0.5))
	{
		// Validate each tap before interpolation. A single foreground texel
		// must not contaminate the background when a silhouette moves.
		const int2 base = int2(floor(prevCoord));
		const float2 fraction = frac(prevCoord);
		float historyAge = 0;
		float weightSum = 0;
		[unroll]
		for (uint i = 0; i < 4; ++i)
		{
			int2 offset = int2(i & 1, i >> 1);
			int2 coord = base + offset;
			float2 weights = lerp(1 - fraction, fraction, float2(offset));
			float weight = weights.x * weights.y;
			if (weight > 0 && all(uint2(coord) < postprocess.resolution))
			{
				uint meta = texture_metadata_history[coord];
				uint count = meta >> 28;
				if (count > 0)
				{
					weight *= DiffuseGeometryWeight(N, prevDepth, DiffuseHistoryNormal(meta), DiffuseHistoryDepth(meta));
					history += texture_color_history[coord] * weight;
					historyAge += count * weight;
					weightSum += weight;
				}
			}
		}

		if (weightSum > 0.05)
		{
			history /= weightSum;
			historyAge /= weightSum;

			// Limit lag during motion or partial disocclusion. Allow a wider
			// range in noisy areas than on uniformly lit surfaces.
			float motionWeight = saturate(length(motion) * 0.25);
			confidence = saturate(weightSum * 3);
			age += uint(round(min(historyAge, lerp(14.0, 13.0, motionWeight)) * confidence));

			// Reduce the residual noise of fully converged surfaces without
			// extending history on newly exposed or moving geometry.
			response = rcp(float(age));
			// Blend into long history gradually. A one-frame fluctuation
			// in age should not multiply the fresh contribution by seven.
			float settled = smoothstep(7.0, 15.0, float(age)) * (1 - 0.25 * motionWeight);
			response = lerp(response, 1.0 / 96.0, settled);
			variance = lerp(history.a, variance, response);
		}
	}

	// Include only new radiance. Repeatedly spreading reprojected
	// history would erase contact shadows and leave moving trails.
	[branch]
	if (age < 10)
	{
		float3 seed = SeedDiffuseHistory(DTid, P, N, viewDepth, current);
		current = lerp(seed, current, smoothstep(3.0, 10.0, float(age)));
	}
	if (age > 1)
	{
		float sigma = sqrt(variance);
		float extent = 1.5 * sigma + 0.1 * Luminance(current) + 0.005;
		// One noisy sample should not reset a well-supported history.
		// Clip along the innovation vector. Independent channel limits
		// shift the chromaticity of a saturated sample.
		float3 delta = history.rgb - current;
		float3 bounded = current + delta * saturate(extent / max(1e-6, max(abs(delta.r), max(abs(delta.g), abs(delta.b)))));
		history.rgb = lerp(bounded, history.rgb, 0.9375 * confidence);
		current = lerp(history.rgb, current, response);
	}
	output_color[DTid] = float4(current, variance);
	output_metadata[DTid] = PackDiffuseHistory(viewDepth, normal, age);
}

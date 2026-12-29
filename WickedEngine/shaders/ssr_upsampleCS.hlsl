#include "globals.hlsli"
#include "stochasticSSRHF.hlsli"
#include "ShaderInterop_Postprocess.h"

PUSHCONSTANT(postprocess, PostProcess);

Texture2D<float4> texture_temporal : register(t0);

Texture2D<float> texture_variance : register(t1);
RWTexture2D<float4> output : register(u0);

// The shared specular GI target stores radiance premultiplied by coverage.
float4 PremultiplyReflection(float4 reflection)
{
	return float4(reflection.rgb * reflection.a, reflection.a);
}

[numthreads(POSTPROCESS_BLOCKSIZE, POSTPROCESS_BLOCKSIZE, 1)]
void main(uint2 pixel : SV_DispatchThreadID)
{
	if (any(pixel >= postprocess.resolution))
		return;

	float depth = texture_depth[pixel];
	float3 guide = texture_normal_roughness[pixel].rgb;
	if (!NeedReflection(guide.b, depth, ssr_roughness_cutoff))
	{
		output[pixel] = 0;
		return;
	}
	uint scale = ssr_downscalefactor;
	if (scale == 1)
	{
		float4 local = texture_temporal[pixel];
		if (guide.b < 0.28)
		{
			output[pixel] = PremultiplyReflection(local);
			return;
		}

		// Denoise rough glossy radiance after reprojection. Keep the
		// footprint out of history and reject neighboring mirror pixels.
		float3 normal = decode_normal(guide.xy);
		float z = compute_lineardepth(depth);
		float4 total = local;
		float weightSum = 1;
		float variance = texture_variance[pixel];
		static const int2 offsets[] = {
			int2(3, 0), int2(0, 3), int2(3, 3), int2(-3, 3),
			int2(6, 1), int2(-1, 6), int2(5, -4), int2(4, 5)
		};
		[loop]
		for (int i = 0; i < 16; ++i)
		{
			int2 tap = int2(pixel) + offsets[i >> 1] * ((i & 1) == 0 ? 1 : -1);
			if (any(uint2(tap) >= postprocess.resolution))
				continue;

			float3 g = texture_normal_roughness[tap].rgb;
			float w = saturate(1 - 8 * abs(g.b - guide.b));
			w *= saturate(12 * dot(normal, decode_normal(g.xy)) - 11);
			w *= saturate(1 - abs(z - compute_lineardepth(texture_depth[tap])) / max(0.035 * z, 1e-5));
			w = sqr(w);
			total += w * texture_temporal[tap];
			weightSum += w;
			variance += w * texture_variance[tap];
		}
		float amount = smoothstep(0.28, 0.45, guide.b) * saturate(0.5 + 96 * sqrt(max(0, variance / weightSum)));
		output[pixel] = PremultiplyReflection(lerp(local, total / weightSum, amount));
		return;
	}

	// For sharp reflections use the actual trace locations. Rough radiance
	// has accumulated over several offsets and lives at the block center.
	float2 center = (pixel + 0.5) / scale - 0.5;
	float2 location = (float2(pixel) - GetRaySamplePixel(0, scale)) / scale;
	float2 coord = lerp(location, center, smoothstep(0.05, 0.25, guide.b));
	int2 base = int2(floor(coord));
	float2 fraction = frac(coord);
	float3 N = decode_normal(guide.rg);
	float z = compute_lineardepth(depth);
	uint2 size;
	texture_temporal.GetDimensions(size.x, size.y);
	float4 sum = 0;
	float weightSum = 0;
	[unroll]
	for (uint i = 0; i < 4; ++i)
	{
		int2 offset = int2(i & 1, i >> 1);
		int2 tap = base + offset;
		if (any(uint2(tap) >= size))
			continue;
		uint2 samplePixel = GetRaySamplePixel(tap, scale);
		float sampleDepth = texture_depth[samplePixel];
		float3 sampleGuide = texture_normal_roughness[samplePixel].rgb;
		if (!NeedReflection(sampleGuide.b, sampleDepth, ssr_roughness_cutoff))
			continue;
		float2 weights = lerp(1 - fraction, fraction, float2(offset));
		float compatibility = saturate(1 - abs(compute_lineardepth(sampleDepth) - z) / max(0.05 * z, 0.0001));
		compatibility *= saturate(1 - 5 * abs(guide.b - sampleGuide.b));
		compatibility *= saturate(5 * dot(N, decode_normal(sampleGuide.rg)) - 4);
		float weight = max(weights.x * weights.y, 0.0001) * sqr(compatibility);
		sum += texture_temporal[tap] * weight;
		weightSum += weight;
	}
	output[pixel] = PremultiplyReflection(sum / max(weightSum, 1e-8));
}

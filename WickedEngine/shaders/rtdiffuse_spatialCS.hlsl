#include "rtdiffuseHF.hlsli"

PUSHCONSTANT(postprocess, PostProcess);

Texture2D<float4> texture_rayIndirectDiffuse : register(t0);
RWTexture2D<float4> texture_resolve : register(u0);
RWTexture2D<float> texture_resolve_variance : register(u1);

// Load the tile and a two-texel border once for the 5x5 filter.
static const uint tileWidth = POSTPROCESS_BLOCKSIZE + 4;
groupshared float4 tileColor[tileWidth * tileWidth];
groupshared float4 tileSurface[tileWidth * tileWidth];

[numthreads(POSTPROCESS_BLOCKSIZE, POSTPROCESS_BLOCKSIZE, 1)]
void main(uint2 DTid : SV_DispatchThreadID, uint2 GTid : SV_GroupThreadID, uint index : SV_GroupIndex)
{
	const int2 origin = int2(DTid - GTid) - 2;
	for (uint i = index; i < tileWidth * tileWidth; i += POSTPROCESS_BLOCKSIZE * POSTPROCESS_BLOCKSIZE)
	{
		int2 coord = origin + int2(i % tileWidth, i / tileWidth);
		tileColor[i] = 0;
		tileSurface[i] = 0;
		if (all(uint2(coord) < postprocess.resolution))
		{
			uint2 pixel = DiffuseSamplePixel(coord, rtdiffuse_downscalefactor, rtdiffuse_frame);
			float depth = texture_depth[pixel];
			tileSurface[i] = float4(decode_normal(texture_normal_roughness[pixel]), depth == 0 ? 0 : compute_lineardepth(depth));
			float3 color = texture_rayIndirectDiffuse[coord].rgb;
			tileColor[i] = float4(color, Luminance(color));
		}
	}
	GroupMemoryBarrierWithGroupSync();
	if (any(DTid >= postprocess.resolution))
		return;

	const uint center = (GTid.y + 2) * tileWidth + GTid.x + 2;
	const float4 surface = tileSurface[center];
	if (surface.w == 0)
	{
		texture_resolve[DTid] = 0;
		texture_resolve_variance[DTid] = 0;
		return;
	}

	// Compare the largest sample to independent support on the same
	// surface. A reciprocal average biases bright and saturated lighting.
	float weights[25];
	float support = 0;
	float highest = 0;
	float second = 0;
	float weightSum = 0;
	[unroll]
	for (int y = -2; y <= 2; ++y)
	{
		[unroll]
		for (int x = -2; x <= 2; ++x)
		{
			uint i = center + y * tileWidth + x;
			float4 neighbor = tileSurface[i];
			float weight = DiffuseGeometryWeight(surface.xyz, surface.w, neighbor.xyz, neighbor.w);
			weight *= exp2(-0.4 * (x * x + y * y));
			if (x == 0 && y == 0)
				weight = 1;
			weights[12 + y * 5 + x] = weight;
			float value = weight > 0.05 ? tileColor[i].w : 0;
			support += sqrt(value) * weight;
			second = max(second, min(highest, value));
			highest = max(highest, value);
			weightSum += weight;
		}
	}

	// Limit isolated HDR hits before they can inflate the temporal variance.
	// Uniform illumination passes through unchanged, even above white.
	float rootMean = support / weightSum;
	float supportedPeak = 6 * sqr(rootMean) + 2 * second * smoothstep(0.1, 0.5, rootMean);
	float limit = max(0.025, min(4 * second, supportedPeak));
	// Thin surfaces can have only one matching tap. Bound the raw hit until
	// additional samples can distinguish highlights from outliers.
	// Confidence fades continuously as the support shrinks.
	limit = lerp(min(max(0.025, highest), 0.125), limit, smoothstep(1, 2, weightSum));
	float3 sum = 0;
	float moment2 = 0;
	[unroll]
	for (int j = 0; j < 25; ++j)
	{
		uint i = center + (j / 5 - 2) * tileWidth + (j % 5 - 2);
		float3 color = tileColor[i].rgb;
		float peak = tileColor[i].w;
		color *= limit / max(limit, peak);
		sum += color * weights[j];
		moment2 += sqr(Luminance(color)) * weights[j];
	}
	float3 mean = sum / weightSum;
	float variance = max(0, moment2 / weightSum - sqr(Luminance(mean)));
	texture_resolve[DTid] = float4(mean, 1);
	texture_resolve_variance[DTid] = min(variance, 65504.0);
}

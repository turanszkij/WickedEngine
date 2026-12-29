#include "rtdiffuseHF.hlsli"
#include "lightingHF.hlsli"
#include "ShaderInterop_DDGI.h"

PUSHCONSTANT(postprocess, PostProcess);

Texture2D<float4> texture_temporal : register(t0);
Texture2D<uint> texture_metadata : register(t1);
RWTexture2D<float4> output : register(u0);

[numthreads(POSTPROCESS_BLOCKSIZE, POSTPROCESS_BLOCKSIZE, 1)]
void main(uint2 DTid : SV_DispatchThreadID)
{
	if (any(DTid >= postprocess.resolution))
		return;

	const uint scale = rtdiffuse_downscalefactor;

	const float depth = texture_depth[DTid];
	if (depth == 0)
	{
		output[DTid] = 0;
		return;
	}

	const float viewDepth = compute_lineardepth(depth);
	const float3 N = decode_normal(texture_normal_roughness[DTid]);
	const float2 coord = (DTid + 0.5) / scale - 0.5;
	const int2 base = int2(floor(coord));
	const float2 fraction = frac(coord);
	const uint2 size = (postprocess.resolution + scale - 1) / scale;

	// Reconstruct from the actual trace samples. Keep a depth-only estimate
	// for subpixel creases that have no matching normal this frame. Falling
	// back to sky irradiance there produces bright, moving seams indoors.
	float4 filtered = 0;
	float variance = 0;
	float age = 0;
	float4 support = 0;
	[unroll]
	for (int y = -1; y <= 2; ++y)
	{
		[unroll]
		for (int x = -1; x <= 2; ++x)
		{
			if (scale == 1 && (x == 2 || y == 2))
				continue;
			int2 tap = base + int2(x, y);
			if (any(uint2(tap) >= size))
				continue;
			uint meta = texture_metadata[tap];
			if ((meta >> 28) == 0)
				continue;
			float sampleDepth = DiffuseHistoryDepth(meta);
			float3 sampleNormal = DiffuseHistoryNormal(meta);
			float2 delta = float2(x, y) - fraction;
			// Widen the footprint only where the stored variance indicates
			// sparse lighting. Keep contact detail in well-sampled regions.
			float4 history = texture_temporal[tap];
			float noise = history.a / (history.a + sqr(Luminance(history.rgb)) + 1e-5);
			float kernel = exp2(-dot(delta, delta) * lerp(1.0, 0.42, noise));
			float error = abs(viewDepth - sampleDepth) / max(viewDepth, 0.001);
			// Reduce the influence of an unconfirmed bright sample at a
			// disocclusion. Normalize with the same weight so uniform
			// radiance remains unchanged even after a camera cut.
			float reliability = min(meta >> 28, 4u) * 0.25;
			kernel *= reliability;
			float4 color = float4(history.rgb, 1);
			support += color * (kernel * sqr(saturate(1 - error * 12)));
			float weight = kernel * DiffuseGeometryWeight(N, viewDepth, sampleNormal, sampleDepth);
			// Restrict reuse across closely spaced layers, allowing a wider
			// depth interval for distant taps on a sloped surface.
			weight *= exp2(-sqr(error / (0.002 + 0.001 * length(delta) * scale)));
			filtered += color * weight;
			variance += history.a * weight;
			age += (meta >> 28) * weight;
		}
	}
	// A screen-space neighborhood without depth support cannot
	// establish sky visibility. Use local irradiance when available.
	float3 fallback;
	if (support.a > 0)
		fallback = support.rgb / max(support.a, 1e-8);
	else if (GetScene().ddgi.probe_buffer >= 0)
	{
		float2 uv = (DTid + 0.5) * GetCamera().internal_resolution_rcp;
		float3 P = GetCamera().screen_to_world(uv, depth, viewDepth);
		half3 direction = 0, color = 0;
		fallback = ddgi_sample_irradiance(P, N, direction, color);
	}
	else
		fallback = GetAmbient(N);
	float confidence = smoothstep(0, 0.12, filtered.a);
	float3 local = lerp(fallback, filtered.rgb / max(filtered.a, 1e-8), confidence);
	variance /= max(filtered.a, 1e-8);

	// A smooth patch can retain low frequency variance after temporal
	// accumulation. Sample a wider neighborhood only for that signal.
	// Keep the wide filter out of history to avoid feedback during motion.
	float noise = variance / (variance + sqr(Luminance(local)) + 1e-5);
	// Newly visible surfaces have too few independent samples for
	// a reliable range test. Prefer coplanar neighbors until history fills.
	float fresh = 1 - smoothstep(1, 12, age / max(filtered.a, 1e-8));
	float uncertainty = max(fresh, smoothstep(0.35, 0.85, noise));
	float strength = confidence * smoothstep(0.05, lerp(0.5, 0.15, fresh), noise);
	[branch]
	if (strength > 0)
	{
		const float2 uv = (DTid + 0.5) * GetCamera().internal_resolution_rcp;
		const float3 P = GetCamera().screen_to_world(uv, depth, viewDepth);
		float4 sum = float4(local, 1);
		// Paired, fixed positions avoid introducing additional temporal noise.
		static const int2 offsets[] = {
			int2(2, 1), int2(-1, 2), int2(3, -2), int2(2, 3),
			int2(5, 1), int2(-1, 5), int2(4, 5), int2(-5, 4),
			int2(7, -2), int2(2, 7), int2(8, 3), int2(-3, 8),
			int2(9, -6), int2(6, 9), int2(11, 1), int2(-1, 11),
			int2(3, -11), int2(11, 3), int2(9, 9), int2(-9, 9)
		};
		[loop]
		for (int i = 0; i < 40; ++i)
		{
			int2 delta = offsets[i >> 1] * ((i & 1) == 0 ? 1 : -1);
			int2 tap = int2(DTid / scale) + delta;
			if (any(uint2(tap) >= size))
				continue;
			uint meta = texture_metadata[tap];
			if ((meta >> 28) == 0)
				continue;
			float z = DiffuseHistoryDepth(meta);
			float3 n = DiffuseHistoryNormal(meta);
			uint2 pixel = DiffuseSamplePixel(tap, scale, rtdiffuse_frame);
			float2 tapUV = (pixel + 0.5) * GetCamera().internal_resolution_rcp;
			float3 Q = GetCamera().screen_to_world(tapUV, compute_inverse_lineardepth(z), z);
			float plane = abs(dot(Q - P, N)) / max(lerp(0.002, 0.005, uncertainty) * viewDepth, 1e-5);
			float normal = saturate(10 * dot(n, N) - 9);
			float weight = sqr(normal * saturate(1 - plane));
			float4 history = texture_temporal[tap];
			float diff = Luminance(history.rgb - local);
			weight *= exp2(-0.006 * dot(delta, delta) - lerp(6, 0.5, uncertainty) * sqr(diff) / (variance + history.a + 1e-6));
			sum += float4(history.rgb, 1) * weight;
		}
		local = lerp(local, sum.rgb / sum.a, strength);
	}
	// Resolve contact detail below the diffuse filter radius. Sample
	// full-resolution depth so the footprint stays fixed as rays rotate.
	// Reject surfaces behind the tangent plane and distant silhouettes.
	const float2 uv = (DTid + 0.5) * GetCamera().internal_resolution_rcp;
	const float3 P = GetCamera().screen_to_world(uv, depth, viewDepth);
	const float3 pixel = GetCamera().screen_to_world(uv + float2(GetCamera().internal_resolution_rcp.x, 0), depth, viewDepth) - P;
	const float radius2 = max(1e-10, min(0.04, 4096 * dot(pixel, pixel)));
	float occlusion = 0;
	static const int2 taps[] = {
		int2(2, 0), int2(0, 2), int2(3, 3), int2(3, -3)
	};
	[unroll]
	for (int j = 0; j < 8; ++j)
	{
		// Use the highest blocker along each direction. Counting multiple
		// samples would double the effect at a solid silhouette.
		int2 offset = taps[j >> 1] * ((j & 1) == 0 ? 1 : -1);
		float horizon = 0;
		[unroll]
		for (int k = 1; k <= 9; k *= 3)
		{
			int2 q = int2(DTid) + offset * k;
			if (any(uint2(q) >= postprocess.resolution))
				continue;
			float d = texture_depth[q];
			if (d == 0)
				continue;
			float3 v = GetCamera().screen_to_world((q + 0.5) * GetCamera().internal_resolution_rcp, d, compute_lineardepth(d)) - P;
			float dist2 = dot(v, v);
			float cosine = saturate(dot(N, v) * rsqrt(max(dist2, 1e-10)) - 0.2);
			horizon = max(horizon, cosine * saturate(1 - dist2 / radius2));
		}
		occlusion += horizon;
	}
	// Average the directional horizons before applying the cosine weight.
	local *= sqr(1 - occlusion / 8);
	output[DTid] = float4(local, 1);
}

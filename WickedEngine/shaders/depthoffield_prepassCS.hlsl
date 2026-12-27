#include "globals.hlsli"
#include "ShaderInterop_Postprocess.h"
#include "depthOfFieldHF.hlsli"

Texture2D<float4> input : register(t0);
Texture2D<float2> neighborhood_mindepth_maxcoc : register(t1);
StructuredBuffer<uint> tiles : register(t2);

RWTexture2D<float3> output_presort : register(u0);
RWTexture2D<float3> output_prefilter : register(u1);

[numthreads(POSTPROCESS_BLOCKSIZE * POSTPROCESS_BLOCKSIZE, 1, 1)]
void main(uint3 Gid : SV_GroupID, uint3 GTid : SV_GroupThreadID)
{
    const uint tile_replicate = sqr(DEPTHOFFIELD_TILESIZE / 2 / POSTPROCESS_BLOCKSIZE);
    const uint tile_idx = Gid.x / tile_replicate;
    const uint tile_packed = tiles[tile_idx];
    const uint2 tile = uint2(tile_packed & 0xFFFF, (tile_packed >> 16) & 0xFFFF);
    const uint subtile_idx = Gid.x % tile_replicate;
    const uint2 subtile = unflatten2D(subtile_idx, DEPTHOFFIELD_TILESIZE / 2 / POSTPROCESS_BLOCKSIZE);
    const uint2 subtile_upperleft = tile * DEPTHOFFIELD_TILESIZE / 2 + subtile * POSTPROCESS_BLOCKSIZE;
    const uint2 pixel = subtile_upperleft + unflatten2D(GTid.x, POSTPROCESS_BLOCKSIZE);
    if (any(pixel >= postprocess.resolution))
        return;

    float3 prefilter;

    const float2 uv = (pixel + 0.5f) * postprocess.resolution_rcp;

#ifdef DEPTHOFFIELD_EARLYEXIT
    output_presort[pixel] = 0;
    prefilter = max(0, input.SampleLevel(sampler_linear_clamp, uv, 0).rgb);

#else

	const float mindepth = neighborhood_mindepth_maxcoc[2 * pixel / DEPTHOFFIELD_TILESIZE].x;
    const float center_depth = texture_lineardepth.SampleLevel(sampler_point_clamp, uv, 0);
	const float coc = get_coc(center_depth);
	const float alpha = SampleAlpha(coc);
	const float2 depthcmp = DepthCmp2(center_depth, mindepth);

    const float backgroundFactor = alpha * depthcmp.x;
    const float foregroundFactor = alpha * depthcmp.y;

	output_presort[pixel] = float3(coc, backgroundFactor, foregroundFactor);

    const float3 center_color = max(0, input.SampleLevel(sampler_linear_clamp, uv, 0).rgb);
    prefilter = center_color;

    [branch]
    if (coc > 1.0f)
    {
        float3 sum_color = center_color;
        float sum_weight = 1.0f;

        const float2 ringScale = 0.5f * coc * GetCamera().aperture_shape * postprocess.resolution_rcp;

        // Inner 4 diagonal taps at 0.5x prefilter radius to prevent radial gaps on sub-pixel point lights
        static const float2 inner_offsets[4] = {
            float2(-0.0884f, -0.0884f),
            float2( 0.0884f, -0.0884f),
            float2(-0.0884f,  0.0884f),
            float2( 0.0884f,  0.0884f),
        };
        [unroll]
        for (uint j = 0; j < 4; ++j)
        {
            const float2 uv2 = GetCamera().clamp_uv_to_scissor(uv + ringScale * inner_offsets[j]);
            const float tap_coc = get_coc(texture_lineardepth.SampleLevel(sampler_point_clamp, uv2, 0));
            const float3 color = max(0, input.SampleLevel(sampler_linear_clamp, uv2, 0).rgb);
            const float weight = saturate(1.0f - abs(tap_coc - coc) * 0.5f);
            sum_color += color * weight;
            sum_weight += weight;
        }

        // Outer 8 taps at 1.0x prefilter radius (~0.125 * coc = 0.5 * ring_spacing at 4 rings)
        [unroll]
        for (uint i = ringSampleCount[0]; i < ringSampleCount[1]; ++i)
        {
            const float2 uv2 = GetCamera().clamp_uv_to_scissor(uv + ringScale * disc[i].xy);
            const float tap_coc = get_coc(texture_lineardepth.SampleLevel(sampler_point_clamp, uv2, 0));
            const float3 color = max(0, input.SampleLevel(sampler_linear_clamp, uv2, 0).rgb);
            const float weight = saturate(1.0f - abs(tap_coc - coc) * 0.5f);
            sum_color += color * weight;
            sum_weight += weight;
        }

        prefilter = sum_color * rcp(sum_weight);
    }

#endif // DEPTHOFFIELD_EARLYEXIT

	output_prefilter[pixel] = prefilter;
}

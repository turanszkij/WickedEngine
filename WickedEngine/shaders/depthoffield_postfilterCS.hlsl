#include "globals.hlsli"
#include "ShaderInterop_Postprocess.h"

PUSHCONSTANT(postprocess, PostProcess);

Texture2D<float3> texture_main : register(t0);
Texture2D<float> texture_alpha : register(t1);
Texture2D<float2> neighborhood_mindepth_maxcoc : register(t2);

RWTexture2D<float3> output_postfilter : register(u0);
RWTexture2D<unorm float> output_alpha : register(u1);

static const float2 circleOffsets[] =
{
	{  0.7071, -0.7071 },
	{ -0.7071,  0.7071 },
	{ -1.0000,  0.0000 },
	{  1.0000,  0.0000 },
	{  0.0000,  0.0000 },
	{ -0.7071, -0.7071 },
	{  0.7071,  0.7071 },
	{ -0.0000, -1.0000 },
	{  0.0000,  1.0000 },
};

void sort3(inout float3 p1, inout float3 p2, inout float3 p3)
{
	float3 minValue = min3(p1, p2, p3);
	float3 medValue = med3(p1, p2, p3);
	float3 maxValue = max3(p1, p2, p3);

	p1 = minValue;
	p2 = medValue;
	p3 = maxValue;
}

[numthreads(POSTPROCESS_BLOCKSIZE, POSTPROCESS_BLOCKSIZE, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
	if (any(DTid.xy >= postprocess.resolution))
		return;

	// Wave-coherent early exit on in-focus tiles
	if (neighborhood_mindepth_maxcoc[2 * DTid.xy / DEPTHOFFIELD_TILESIZE].y < 1.0f)
	{
		output_postfilter[DTid.xy] = texture_main[DTid.xy];
		output_alpha[DTid.xy] = 1.0f;
		return;
	}

	const float2 pixel_center = DTid.xy + 0.5f;

	// 3x3 circular median filter [Smith1996] on color: removes residual point-light ringing while keeping bokeh disc edges crisp
	float3 p[9];
	[unroll]
	for (uint i = 0; i < 9; ++i)
	{
		const float2 tap_uv = GetCamera().clamp_uv_to_scissor((pixel_center + circleOffsets[i]) * postprocess.resolution_rcp);
		p[i] = texture_main.SampleLevel(sampler_point_clamp, tap_uv, 0);
	}
	sort3(p[0], p[1], p[2]);
	sort3(p[3], p[4], p[5]);
	sort3(p[6], p[7], p[8]);

	p[6] = max3(p[0], p[3], p[6]);
	p[2] = min3(p[2], p[5], p[8]);

	sort3(p[1], p[4], p[7]);
	sort3(p[2], p[4], p[6]);

	const float3 color = p[4];

	// 4-tap bilinear 3x3 tent filter on foreground alpha for smooth foreground edges
	const float2 uv = pixel_center * postprocess.resolution_rcp;
	const float2 half_texel = 0.5f * postprocess.resolution_rcp;
	const float alpha = 0.25f * (
		texture_alpha.SampleLevel(sampler_linear_clamp, GetCamera().clamp_uv_to_scissor(uv + float2(-half_texel.x, -half_texel.y)), 0) +
		texture_alpha.SampleLevel(sampler_linear_clamp, GetCamera().clamp_uv_to_scissor(uv + float2( half_texel.x, -half_texel.y)), 0) +
		texture_alpha.SampleLevel(sampler_linear_clamp, GetCamera().clamp_uv_to_scissor(uv + float2(-half_texel.x,  half_texel.y)), 0) +
		texture_alpha.SampleLevel(sampler_linear_clamp, GetCamera().clamp_uv_to_scissor(uv + float2( half_texel.x,  half_texel.y)), 0)
	);

	output_postfilter[DTid.xy] = color;
	output_alpha[DTid.xy] = alpha;
}

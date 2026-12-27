#include "globals.hlsli"
#include "ShaderInterop_Postprocess.h"

// Purpose of this shader: blends the two sides of edges together by uv-mirroring

PUSHCONSTANT(postprocess, PostProcess);

Texture2D<half4> input : register(t0);
Texture2D<half2> mask : register(t1);
Texture2D<uint2> edgemap : register(t2);

static const uint NO_EDGE = 0xFFFF;

float4 main(float4 pos : SV_Position) : SV_Target
{
	const uint2 pixel = pos.xy;
	const uint2 edge = edgemap[pixel];
	if (edge.x == NO_EDGE)
		discard;

	const float2 best_offset = (float2)edge - (float2)pixel;
	const float best_dist = length(best_offset);
	const float dist_weight = saturate(0.5 - best_dist / postprocess.params0.x);
	if (dist_weight <= 0)
		discard;

	const half2 current_mask = mask[pixel];
	const half2 edge_mask = mask[edge];
	const half current_id = current_mask.x;
	const half edge_id = edge_mask.x;
	const float distance_falloff = max(current_mask.y, edge_mask.y) * postprocess.params0.y;
	if (distance_falloff <= 0)
		discard;

	ShaderCamera camera = GetCamera();
	const float3 P = reconstruct_position(pos.xy * postprocess.resolution_rcp, texture_depth[pixel], camera);
	
	const float2 uv = (pixel + best_offset * 2 + 0.5) * postprocess.resolution_rcp; // *2 : mirroring to the other side of the seam
	const half4 rrrr = input.GatherRed(sampler_linear_clamp, uv);
	const half4 gggg = input.GatherGreen(sampler_linear_clamp, uv);
	const half4 bbbb = input.GatherBlue(sampler_linear_clamp, uv);
	const half4 iiii = mask.GatherRed(sampler_linear_clamp, uv);
	const float4 dddd = texture_depth.GatherRed(sampler_linear_clamp, uv);
	float3 other_color = 0;
	half sum = 0;
	float dweight = 0;
	for (uint i = 0; i < 4; ++i)
	{
		// The gathered values are validated and invalid samples discarded
		const half id = iiii[i];
		if (id != current_id && id == edge_id) // only allow blending into different region, and only if it's the same as edge id
		{
			const float3 p0 = reconstruct_position(uv, dddd[i], camera);
			const float diff = length(p0 - P);
			dweight += saturate(1 - diff / distance_falloff); // distance-based weighting
			other_color += float3(rrrr[i], gggg[i], bbbb[i]);
			sum++;
		}
	}

	if (sum <= 0)
		discard;

	other_color /= sum;
	dweight /= sum;
	const float weight = dist_weight * dweight;
	if (weight <= 0)
		discard;

	return float4(other_color, weight);
}

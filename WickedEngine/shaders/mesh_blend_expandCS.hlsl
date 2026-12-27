#include "globals.hlsli"
#include "ShaderInterop_Postprocess.h"

// Purpose of this shader: used for multipass jump flood to expand edges.
//	Always replaces edges only if a closer one was found, working down from high to low spread and improving precision in each pass

PUSHCONSTANT(postprocess, PostProcess);

Texture2D<uint2> edgemap : register(t0);
Texture2D<half2> mask : register(t1);

RWTexture2D<uint2> output : register(u0);

static const uint NO_EDGE = 0xFFFF;

static const int2 offsets[] = {
	int2(-1, 0),
	int2(1, 0),
	int2(0, -1),
	int2(0, 1),
	
	int2(-1, -1),
	int2(-1, 1),
	int2(1, -1),
	int2(1, 1),
};

[numthreads(8, 8, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
	if (any(DTid.xy >= postprocess.resolution))
		return;

	const half current_id = mask[DTid.xy].x;
	if (current_id == 0)
	{
		output[DTid.xy] = NO_EDGE;
		return;
	}
	
	uint2 current_edge = edgemap[DTid.xy];
	float best_dist = FLT_MAX;
	if (current_edge.x != NO_EDGE)
	{
		const float2 current_diff = (float2)DTid.xy - (float2)current_edge;
		best_dist = dot(current_diff, current_diff);
	}

	const int step = (int)postprocess.params0.x;
	const int2 max_coord = (int2)postprocess.resolution - 1;

	for (uint i = 0; i < arraysize(offsets); ++i)
	{
		const uint2 edge = edgemap[clamp((int2)DTid.xy + offsets[i] * step, 0, max_coord)];
		if (edge.x == NO_EDGE || all(edge == current_edge))
			continue;

		const float2 diff = (float2)DTid.xy - (float2)edge;
		const float dist = dot(diff, diff);
		if (dist < best_dist)
		{
			const half id = mask[edge].x;
			if (id != current_id)
			{
				best_dist = dist;
				current_edge = edge;
			}
		}
	}

	output[DTid.xy] = current_edge;
}

#include "globals.hlsli"
#include "ShaderInterop_Postprocess.h"

Texture2D<float2> tilemax : register(t0);
Texture2D<float2> tilemin : register(t1);

RWStructuredBuffer<PostprocessTileStatistics> tile_statistics : register(u0);
RWStructuredBuffer<uint> tiles_earlyexit : register(u1);
RWStructuredBuffer<uint> tiles_cheap : register(u2);
RWStructuredBuffer<uint> tiles_expensive : register(u3);
RWTexture2D<float2> output : register(u4);

static const uint tile_replicate = sqr(MOTIONBLUR_TILESIZE / POSTPROCESS_BLOCKSIZE);

[numthreads(POSTPROCESS_BLOCKSIZE, POSTPROCESS_BLOCKSIZE, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
	uint2 dim;
	output.GetDimensions(dim.x, dim.y);
	if(any(DTid.xy >= dim))
		return;

	float max_magnitude = 0;
	float2 max_velocity = 0;
	float2 neighbor_max[9];
	float2 neighbor_min[9];
	uint idx = 0;

	[unroll]
	for (int x = -1; x <= 1; ++x)
	{
		[unroll]
		for (int y = -1; y <= 1; ++y)
		{
			const int2 coord = clamp(int2(DTid.xy) + int2(x, y), int2(0, 0), int2(dim) - 1);
			const float2 vmax = tilemax[coord];
			const float2 vmin = tilemin[coord];
			neighbor_max[idx] = vmax;
			neighbor_min[idx] = vmin;
			idx++;

			const float magnitude = length(vmax);
			if (magnitude > max_magnitude)
			{
				max_magnitude = magnitude;
				max_velocity = vmax;
			}
		}
	}

	float max_delta = 0;
	[unroll]
	for (uint i = 0; i < 9; ++i)
	{
		max_delta = max(max_delta, length(neighbor_max[i] - max_velocity));
		max_delta = max(max_delta, length(neighbor_min[i] - max_velocity));
	}

	const uint tile = (DTid.x & 0xFFFF) | ((DTid.y & 0xFFFF) << 16);

	uint prevCount;
	if (max_magnitude < 0.5f)
	{
		InterlockedAdd(tile_statistics[0].dispatch_earlyexit.ThreadGroupCountX, tile_replicate, prevCount);
		tiles_earlyexit[prevCount / tile_replicate] = tile;
		output[DTid.xy] = 0;
	}
	else if (max_delta < 1.0)
	{
		InterlockedAdd(tile_statistics[0].dispatch_cheap.ThreadGroupCountX, tile_replicate, prevCount);
		tiles_cheap[prevCount / tile_replicate] = tile;
		output[DTid.xy] = max_velocity;
	}
	else
	{
		InterlockedAdd(tile_statistics[0].dispatch_expensive.ThreadGroupCountX, tile_replicate, prevCount);
		tiles_expensive[prevCount / tile_replicate] = tile;
		output[DTid.xy] = max_velocity;
	}
}

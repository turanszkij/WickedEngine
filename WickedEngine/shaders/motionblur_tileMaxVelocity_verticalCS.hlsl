#include "globals.hlsli"
#include "ShaderInterop_Postprocess.h"

Texture2D<float2> tilemax_horizontal : register(t0);
Texture2D<float2> tilemin_horizontal : register(t1);

RWTexture2D<float2> tilemax : register(u0);
RWTexture2D<float2> tilemin : register(u1);

[numthreads(POSTPROCESS_BLOCKSIZE, POSTPROCESS_BLOCKSIZE, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
	uint2 dim;
	tilemax.GetDimensions(dim.x, dim.y);
	if (any(DTid.xy >= dim))
		return;

	uint2 input_dim;
	tilemax_horizontal.GetDimensions(input_dim.x, input_dim.y);

	const uint2 tile_upperleft = uint2(DTid.x, DTid.y * MOTIONBLUR_TILESIZE);
	const uint max_y = min(tile_upperleft.y + MOTIONBLUR_TILESIZE, input_dim.y);
	float max_magnitude = -1;
	float2 max_velocity = 0;
	float min_magnitude = 100000;
	float2 min_velocity = 0;

	[loop]
	for (uint y = tile_upperleft.y; y < max_y; ++y)
	{
		const uint2 pixel = uint2(tile_upperleft.x, y);
		float2 velocity = tilemax_horizontal[pixel];
		float magnitude = length(velocity);
		if (magnitude > max_magnitude)
		{
			max_magnitude = magnitude;
			max_velocity = velocity;
		}

		velocity = tilemin_horizontal[pixel];
		magnitude = length(velocity);
		if (magnitude < min_magnitude || (magnitude == min_magnitude && dot(velocity, max_velocity) < dot(min_velocity, max_velocity)))
		{
			min_magnitude = magnitude;
			min_velocity = velocity;
		}
	}

	tilemax[DTid.xy] = max_velocity;
	tilemin[DTid.xy] = min_velocity;
}

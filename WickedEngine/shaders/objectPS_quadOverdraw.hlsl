#include "globals.hlsli"

struct PSInput
{
	float4 pos : SV_POSITION;
};

[[vk::image_format("r32ui")]] RWTexture2D<uint> output_overdraw : register(u0);

void main(PSInput input)
{
	uint width, height;
	output_overdraw.GetDimensions(width, height);
	const uint2 pixel = uint2(input.pos.xy);
	if (pixel.x < width && pixel.y < height)
	{
		InterlockedAdd(output_overdraw[pixel], 1);
	}
}

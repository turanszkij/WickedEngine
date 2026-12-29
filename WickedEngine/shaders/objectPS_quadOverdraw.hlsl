#define OBJECTSHADER_LAYOUT_COMMON
#include "objectHF.hlsli"

[[vk::image_format("r32ui")]] RWTexture2D<uint> output_overdraw : register(u0);

void main(PixelInput input)
{
	uint width, height;
	output_overdraw.GetDimensions(width, height);
	const uint2 pixel = uint2(input.pos.xy);
	if (pixel.x < width && pixel.y < height)
	{
		// The overdraw target is rendered at half resolution (one pixel per 2x2 screen quad):
		InterlockedAdd(output_overdraw[pixel], 1);
	}
}

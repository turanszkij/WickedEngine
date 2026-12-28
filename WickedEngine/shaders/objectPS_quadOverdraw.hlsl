#include "globals.hlsli"

struct PSInput
{
	float4 pos : SV_POSITION;
	nointerpolation uint2 ids : TEXCOORD0;
};

// One entry per 2x2 pixel quad, plus a per-quad key used to avoid counting a triangle
// more than once when its 2x2 quad covers several pixels:
[[vk::image_format("r32ui")]] RWTexture2D<uint> output_overdraw : register(u0);
[[vk::image_format("r32ui")]] RWTexture2D<uint> output_key : register(u1);

void main(PSInput input, uint primitiveID : SV_PrimitiveID)
{
	uint width, height;
	output_overdraw.GetDimensions(width, height);

	const uint2 quad = uint2(input.pos.xy) >> 1;
	if (quad.x >= width || quad.y >= height)
		return;

	// Unique-ish nonzero key for this triangle (hash of primitive, instance and geometry index):
	uint key = (primitiveID * 73856093u) ^ (input.ids.x * 19349663u) ^ (input.ids.y * 83492791u);
	key = (key & 0x7FFFFFFFu) | 0x80000000u;

	// The first fragment of a triangle hitting this 2x2 quad increments the count, other
	// fragments of the same triangle in the same quad see their key already stored and skip:
	uint prev = output_key[quad];
	while (true)
	{
		uint original;
		InterlockedCompareExchange(output_key[quad], prev, key, original);
		if (original == prev)
		{
			break;
		}
		prev = original;
	}
	if (prev != key)
	{
		InterlockedAdd(output_overdraw[quad], 1);
	}
}

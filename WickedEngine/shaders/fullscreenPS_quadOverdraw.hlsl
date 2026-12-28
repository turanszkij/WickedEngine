#include "globals.hlsli"

Texture2D<uint> input_overdraw : register(t0);

struct PSInput
{
	float4 pos : SV_POSITION;
	float2 uv : TEXCOORD;
};

float4 main(PSInput input) : SV_TARGET
{
	const uint2 pixel = uint2(input.pos.xy);
	const uint count = input_overdraw.Load(int3(pixel, 0));

	// Transparent where no opaque geometry was drawn, so the scene remains visible:
	if (count == 0)
		return float4(0, 0, 0, 0);

	float3 color;
	if (count == 1)
		color = float3(0.0, 1.0, 0.0); // green
	else if (count == 2)
		color = float3(1.0, 1.0, 0.0); // yellow
	else if (count == 3)
		color = float3(1.0, 0.5, 0.0); // orange
	else if (count < 8)
		color = float3(1.0, 0.0, 0.0); // red
	else
		color = float3(1.0, 0.0, 1.0); // magenta

	const float alpha = 0.85;
	return float4(color * alpha, alpha);
}

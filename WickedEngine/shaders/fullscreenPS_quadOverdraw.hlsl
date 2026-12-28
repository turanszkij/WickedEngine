#include "globals.hlsli"

Texture2D<uint> input_overdraw : register(t0);

struct PSInput
{
	float4 pos : SV_POSITION;
	float2 uv : TEXCOORD;
};

// Unreal-style quad overdraw heatmap ramp (dark blue -> blue -> cyan -> green -> yellow -> orange -> red -> magenta -> white)
float3 overdraw_ramp(float count)
{
	const float3 c0 = float3(0.008, 0.010, 0.025); // background / no geometry
	const float3 c1 = float3(0.0, 0.12, 0.60);     // low overdraw: blue
	const float3 c2 = float3(0.0, 0.35, 1.0);      // blue
	const float3 c3 = float3(0.0, 0.75, 1.0);      // light blue / cyan
	const float3 c4 = float3(0.12, 1.0, 0.18);     // green
	const float3 c5 = float3(1.0, 0.96, 0.0);      // yellow
	const float3 c6 = float3(1.0, 0.45, 0.0);      // orange
	const float3 c7 = float3(1.0, 0.0, 0.0);       // red
	const float3 c8 = float3(1.0, 0.0, 1.0);       // magenta
	const float3 c9 = float3(1.0, 1.0, 1.0);       // white

	if (count <= 0.0) return c0;
	if (count < 1.0) return lerp(c0, c1, count);
	if (count < 2.0) return lerp(c1, c2, count - 1.0);
	if (count < 3.0) return lerp(c2, c3, count - 2.0);
	if (count < 4.0) return lerp(c3, c4, count - 3.0);
	if (count < 5.0) return lerp(c4, c5, count - 4.0);
	if (count < 6.0) return lerp(c5, c6, count - 5.0);
	if (count < 7.0) return lerp(c6, c7, count - 6.0);
	if (count < 8.0) return lerp(c7, c8, count - 7.0);
	if (count < 9.0) return lerp(c8, c9, count - 8.0);
	return c9;
}

float4 main(PSInput input) : SV_TARGET
{
	// Use the fullscreen UVs to sample the overdraw texture so the result fills the current
	// viewport correctly even when it is offset (e.g. Editor 3D viewport) or scaled (resolutionScale):
	uint width, height;
	input_overdraw.GetDimensions(width, height);
	const float2 uv = saturate(input.uv);
	const uint2 pixel = min(uint2(uv * float2(width, height)), uint2(width - 1, height - 1));
	const uint raw = input_overdraw.Load(int3(pixel, 0));

	const bool wireframe = (raw & 0x80000000u) != 0u;
	const uint count = raw & 0x7FFFFFFFu;

	float3 color = overdraw_ramp((float)count);

	if (wireframe)
	{
		// Unreal's quad overdraw view draws the geometry wireframe in blue on top of the heatmap:
		const float3 wire_color = float3(0.10, 0.55, 1.0);
		color = lerp(color, wire_color, 0.60);
	}

	return float4(color, 1.0);
}

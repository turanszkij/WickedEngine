#include "globals.hlsli"
#include "ShaderInterop_Postprocess.h"

PUSHCONSTANT(postprocess, PostProcess);

#ifdef MSAA
Texture2DMS<float4> input : register(t0);
#else
Texture2D<float4> input : register(t0);
#endif // MSAA

RWTexture2D<float4> output : register(u0);

[numthreads(POSTPROCESS_BLOCKSIZE, POSTPROCESS_BLOCKSIZE, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
	if (DTid.x >= postprocess.resolution.x || DTid.y >= postprocess.resolution.y)
		return;

	const float2 uv = (DTid.xy + 0.5f) * postprocess.resolution_rcp;

	const bool hdrToSRGB = postprocess.params0.x > 0;

	float4 color = 0;

#ifdef MSAA
	uint2 dim;
	uint sampleCount;
	input.GetDimensions(dim.x, dim.y, sampleCount);
	const int2 max_coord = int2(dim) - 1;
	const int2 center = int2(uv * dim);
	const int2 coords[4] = {
		clamp(center + int2(-1, -1), 0, max_coord),
		clamp(center + int2( 1, -1), 0, max_coord),
		clamp(center + int2(-1,  1), 0, max_coord),
		clamp(center + int2( 1,  1), 0, max_coord)
	};
	for (uint i = 0; i < 4; ++i)
	{
		float4 pixel_color = 0;
		for (uint sam = 0; sam < sampleCount; ++sam)
		{
			pixel_color += input.Load(coords[i], sam);
		}
		pixel_color /= float(sampleCount);
		color += tonemap(pixel_color);
	}
	color /= 4.0f;
#else
	uint2 dim;
	input.GetDimensions(dim.x, dim.y);
	float2 dim_rcp = rcp(dim);

	color += tonemap(input.SampleLevel(sampler_linear_clamp, uv + float2(-1, -1) * dim_rcp, 0));
	color += tonemap(input.SampleLevel(sampler_linear_clamp, uv + float2(1, -1) * dim_rcp, 0));
	color += tonemap(input.SampleLevel(sampler_linear_clamp, uv + float2(-1, 1) * dim_rcp, 0));
	color += tonemap(input.SampleLevel(sampler_linear_clamp, uv + float2(1, 1) * dim_rcp, 0));

	color /= 4.0f;
#endif // MSAA
	
	color.rgb = inverse_tonemap(color.rgb);

	if (hdrToSRGB)
	{
		// reverse of the IMAGE_FLAG_OUTPUT_COLOR_SPACE_LINEAR in imagePS
		//	this is used when scene HDR result is used for GUI background
		color.rgb = ApplySRGBCurve_Fast(color.rgb);
	}

	output[DTid.xy] = color;
}

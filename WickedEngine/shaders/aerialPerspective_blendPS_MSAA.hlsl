#include "globals.hlsli"

Texture2D<float4> texture_aerial : register(t0);
Texture2DMS<uint> input_primitiveID : register(t1);

float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD, out uint coverage : SV_Coverage) : SV_Target
{
	const uint2 pixel = uint2(pos.xy);
	uint2 dim;
	uint sampleCount;
	input_primitiveID.GetDimensions(dim.x, dim.y, sampleCount);

	coverage = 0;
	for (uint sam = 0; sam < sampleCount; ++sam)
	{
		if (input_primitiveID.Load(pixel, sam) != 0)
		{
			coverage |= 1u << sam;
		}
	}

	if (coverage == 0)
	{
		discard;
	}

	float4 color = texture_aerial[pixel];

	// If sample 0 was sky (so aerialPerspectiveCS wrote 0), grab average of non-zero neighbors for covered geometry samples:
	[branch]
	if (color.a == 0 && all(color.rgb == 0))
	{
		float4 sum = 0;
		float count = 0;
		const int2 max_coord = int2(dim) - 1;
		[unroll]
		for (int y = -1; y <= 1; ++y)
		{
			[unroll]
			for (int x = -1; x <= 1; ++x)
			{
				if (x == 0 && y == 0)
					continue;
				float4 n = texture_aerial[clamp(int2(pixel) + int2(x, y), 0, max_coord)];
				if (n.a > 0 || any(n.rgb > 0))
				{
					sum += n;
					count += 1.0;
				}
			}
		}
		if (count > 0)
		{
			color = sum / count;
		}
	}

	return color;
}

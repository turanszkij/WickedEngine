#include "globals.hlsli"

struct CopyDepthPush
{
	int2 offset;
};
PUSHCONSTANT(push, CopyDepthPush);

Texture2D<float> input_depth : register(t0);

float main(float4 pos : SV_Position) : SV_Depth
{
	return input_depth[int2(pos.xy) + push.offset];
}

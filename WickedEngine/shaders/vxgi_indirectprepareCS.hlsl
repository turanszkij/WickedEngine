#include "globals.hlsli"
#include "ShaderInterop_VXGI.h"

RWStructuredBuffer<uint> indirectBuffer : register(u0);

[numthreads(1, 1, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
	uint tileCount = min(indirectBuffer[3], VXGI_MAX_LARGE_TILES);
	indirectBuffer[0] = tileCount;
	indirectBuffer[1] = 1;
	indirectBuffer[2] = 1;
	indirectBuffer[3] = tileCount;
}

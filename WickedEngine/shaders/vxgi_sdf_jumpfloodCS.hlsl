#include "globals.hlsli"

Texture3D<float> input_sdf : register(t0);

RWTexture3D<float> output_sdf : register(u0);

struct Push
{
	uint axis; // 0 = X (sdf_temp -> sdf_write), 1 = Y (sdf_write -> sdf_temp), 2 = Z (sdf_temp -> sdf_write, finalize world distance)
};
PUSHCONSTANT(push, Push);

static const float VXGI_SDF_INF = 60000.0; // fits cleanly in R16_FLOAT (max 65504) and exceeds 3 * 127^2
static const uint VXGI_SDF_GROUPSIZE = 64;
groupshared float s_line[256];

[numthreads(VXGI_SDF_GROUPSIZE, 1, 1)]
void main(uint3 Gid : SV_GroupID, uint groupIndex : SV_GroupIndex)
{
	const uint res = GetFrame().vxgi.resolution;
	const uint clipmap_start = (uint)g_xVoxelizer.clipmap_index * res;

	// Load 1D scanline into groupshared memory:
	for (uint i = groupIndex; i < res; i += VXGI_SDF_GROUPSIZE)
	{
		uint3 coord;
		if (push.axis == 0)
			coord = uint3(i, Gid.y, Gid.z);
		else if (push.axis == 1)
			coord = uint3(Gid.x, i + clipmap_start, Gid.z);
		else
			coord = uint3(Gid.x, Gid.y, i);

		s_line[i] = input_sdf[coord];
	}

	GroupMemoryBarrierWithGroupSync();

	const float voxelFullSize = g_xVoxelizer.clipmap.voxelSize * 2.0;
	const float maxDist = voxelFullSize * (float)res;

	// Exact 1D squared Euclidean distance transform along this axis:
	for (uint i = groupIndex; i < res; i += VXGI_SDF_GROUPSIZE)
	{
		float best = s_line[i];
		if (best > 0.0)
		{
			for (uint j = 0; j < res; ++j)
			{
				float d = (float)i - (float)j;
				best = min(best, s_line[j] + d * d);
			}
		}

		uint3 outCoord;
		float outVal;
		if (push.axis == 0)
		{
			outCoord = uint3(i, Gid.y + clipmap_start, Gid.z);
			outVal = min(best, VXGI_SDF_INF);
		}
		else if (push.axis == 1)
		{
			outCoord = uint3(Gid.x, i, Gid.z);
			outVal = min(best, VXGI_SDF_INF);
		}
		else
		{
			outCoord = uint3(Gid.x, Gid.y + clipmap_start, i);
			outVal = (best >= VXGI_SDF_INF - 1000.0) ? maxDist : min(sqrt(best) * voxelFullSize, maxDist);
		}

		output_sdf[outCoord] = outVal;
	}
}

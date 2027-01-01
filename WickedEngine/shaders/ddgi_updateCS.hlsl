#define DISABLE_HALF_PRECISION // compiler issue
#include "globals.hlsli"
#include "ShaderInterop_DDGI.h"
#include "bc6h.hlsli"

// This shader collects all traced rays (one probe per thread group) and integrates them
//	Rays are first gathered to shared memory
//	Then for each pixel, all traced rays will be evaluated and contributed, weighted based on pixel's own direction and ray's direction
//	This shader will run twice in DDGI, once it integrates the radiances
//	After that it will also integrate the ray depths, when DDGI_UPDATE_DEPTH is defined
//	Based on: https://github.com/diharaw/hybrid-rendering/blob/master/src/shaders/gi/gi_probe_update.glsl

PUSHCONSTANT(push, DDGIPushConstants);

StructuredBuffer<DDGIRayDataPacked> ddgiRayBuffer : register(t0);
Buffer<uint> ddgiRayCountBuffer : register(t1);

static const float WEIGHT_EPSILON = 0.0001;

#ifdef DDGI_UPDATE_DEPTH
static const uint THREADCOUNT = DDGI_DEPTH_RESOLUTION;
static const uint RESOLUTION = DDGI_DEPTH_RESOLUTION;
RWTexture2D<float2> output : register(u0);
groupshared uint shared_depths[DDGI_DEPTH_RESOLUTION * DDGI_DEPTH_RESOLUTION];
#else
static const uint THREADCOUNT = DDGI_COLOR_RESOLUTION;
static const uint RESOLUTION = DDGI_COLOR_RESOLUTION;
RWStructuredBuffer<DDGIVarianceDataPacked> varianceBuffer : register(u0);
groupshared half shared_r[DDGI_COLOR_RESOLUTION][DDGI_COLOR_RESOLUTION];
groupshared half shared_g[DDGI_COLOR_RESOLUTION][DDGI_COLOR_RESOLUTION];
groupshared half shared_b[DDGI_COLOR_RESOLUTION][DDGI_COLOR_RESOLUTION];
#endif // DDGI_UPDATE_DEPTH

RWStructuredBuffer<DDGIProbe> ddgiProbeBuffer : register(u1);

static const uint CACHE_SIZE = THREADCOUNT * THREADCOUNT;
groupshared DDGIRayData ray_cache[CACHE_SIZE];

static const int3 voxel_neighbors[] = {
	// First priority is direct straight neighbors:
	int3(-1, 0, 0),
	int3(1, 0, 0),
	int3(0, -1, 0),
	int3(0, 1, 0),
	int3(0, 0, -1),
	int3(0, 0, 1),

	// Second priority is diagonal neighbors:
	int3(-1, 0, -1),
	int3(1, 0, -1),
	int3(-1, 0, 1),
	int3(1, 0, 1),
	int3(-1, -1, -1),
	int3(1, -1, -1),
	int3(-1, -1, 1),
	int3(1, -1, 1),
	int3(-1, 1, -1),
	int3(1, 1, -1),
	int3(-1, 1, 1),
	int3(1, 1, 1),
};
int3 get_nearby_empty_voxel(ShaderVoxelGrid voxelgrid, uint3 coord)
{
	for(uint i = 0; i < arraysize(voxel_neighbors); ++i)
	{
		if(!voxelgrid.check_voxel(coord + voxel_neighbors[i]))
			return voxel_neighbors[i];
	}
	return 0;
}

[numthreads(THREADCOUNT, THREADCOUNT, 1)]
void main(uint2 GTid : SV_GroupThreadID, uint2 Gid : SV_GroupID, uint groupIndex : SV_GroupIndex)
{
	const uint probeIndex = Gid.x;
	const uint3 probeCoord = ddgi_probe_coord(probeIndex);
	const float maxDistance = ddgi_max_distance();

#ifdef DDGI_UPDATE_DEPTH
	[branch]
	if (groupIndex == 0 && push.frameIndex == 0)
	{
		ddgiProbeBuffer[probeIndex].offset = 0;
	}
	const float3 probe_limit = ddgi_cellsize() * 0.5;
	float3 probeOffsetNew = 0;
	const float probeOffsetDistance = maxDistance * DDGI_KEEP_DISTANCE;
#endif // DDGI_UPDATE_DEPTH

#ifdef DDGI_UPDATE_DEPTH
	float2 result = 0; // this must be full precision, otherwise popping will occur!
	const uint2 pixel_topleft = ddgi_probe_depth_pixel(probeCoord);
	const uint2 pixel_current = pixel_topleft + GTid.xy;
	const uint2 copy_coord = pixel_topleft - 1;
#else
	// Full precision: this accumulates the radiance of up to DDGI_MAX_RAYCOUNT
	// (512) rays before dividing by total_weight. In half precision that
	// running sum overflows to +Inf for bright probes, which then poisons the
	// probe and spreads. (The averaged result is cast back to half afterwards.)
	float3 result = 0;
#endif // DDGI_UPDATE_DEPTH

	const half3 texel_direction = decode_oct((((GTid.xy % RESOLUTION) + 0.5) / RESOLUTION) * 2 - 1);

	float total_weight = 0;

	const uint ray_count = min(ddgiRayCountBuffer[probeIndex] * DDGI_RAY_BUCKET_COUNT, DDGI_MAX_RAYCOUNT);
	uint remaining_rays = ray_count;
	uint offset = 0;

	while (remaining_rays > 0)
	{
		uint num_rays = min(CACHE_SIZE, remaining_rays);

		if (groupIndex < num_rays)
		{
			ray_cache[groupIndex] = ddgiRayBuffer[probeIndex * DDGI_MAX_RAYCOUNT + groupIndex + offset].load();
		}

		GroupMemoryBarrierWithGroupSync();

		for (uint r = 0; r < num_rays; ++r)
		{
			DDGIRayData ray = ray_cache[r];

#ifdef DDGI_UPDATE_DEPTH
			half depth;
			if (ray.depth > 0)
			{
				depth = clamp(ray.depth - 0.01, 0, maxDistance);
			}
			else
			{
				depth = maxDistance;
			}

			if (depth < probeOffsetDistance)
			{
				probeOffsetNew -= ray.direction * (probeOffsetDistance - depth);
			}
#else
			const half3 radiance = ray.radiance.rgb;
#endif // DDGI_UPDATE_DEPTH

			half weight = saturate(dot(texel_direction, ray.direction));
#ifdef DDGI_UPDATE_DEPTH
			weight = pow(weight, 64);
#endif // DDGI_UPDATE_DEPTH

			if (weight > WEIGHT_EPSILON)
			{
#ifdef DDGI_UPDATE_DEPTH
				result += half2(depth, sqr(depth)) * weight;
#else
				result += ray.radiance.rgb * weight;
#endif // DDGI_UPDATE_DEPTH

				total_weight += weight;
			}
		}

		GroupMemoryBarrierWithGroupSync();

		remaining_rays -= num_rays;
		offset += num_rays;
	}

	if (total_weight > WEIGHT_EPSILON)
	{
		result /= total_weight;
	}

#ifdef DDGI_UPDATE_DEPTH
	const half2 prev_result = output[pixel_current].xy;
	if (push.frameIndex > 0)
	{
		// A sparse ray set may miss this texel's narrow lobe entirely.
		// No observation is different from an occluder at zero distance.
		result = total_weight > WEIGHT_EPSILON ? lerp(prev_result, result, 0.02) : prev_result;
	}
	shared_depths[flatten2D(GTid, DDGI_DEPTH_RESOLUTION)] = pack_half2(result);
	output[pixel_current] = result;

	GroupMemoryBarrierWithGroupSync();

	// Copy depth borders:
	for (uint index = groupIndex; index < arraysize(DDGI_DEPTH_BORDER_OFFSETS); index += THREADCOUNT * THREADCOUNT)
	{
		uint src_coord = flatten2D(DDGI_DEPTH_BORDER_OFFSETS[index].xy - 1, DDGI_DEPTH_RESOLUTION);
		uint2 dst_coord = copy_coord + DDGI_DEPTH_BORDER_OFFSETS[index].zw;
		output[dst_coord] = unpack_half2(shared_depths[src_coord]);
	}

	[branch]
	if (groupIndex == 0)
	{
		// The ray budget changes with variance and camera visibility. Average
		// the repulsion over the sphere so the equilibrium stays put. A plane
		// through the probe covers half the sphere with mean cosine 1/2.
		probeOffsetNew *= 4.0 / max(1u, ray_count);

		[branch]
		if(GetScene().voxelgrid.IsValid())
		{
			// If there is a voxel grid, that can help offset the probes when they are stuck in closed spaces:
			ShaderVoxelGrid voxelgrid = GetScene().voxelgrid;
			uint3 coord = voxelgrid.world_to_coord(ddgi_probe_position_rest(probeCoord));
			if(voxelgrid.check_voxel(coord))
			{
				probeOffsetNew += get_nearby_empty_voxel(voxelgrid, coord) * voxelgrid.voxelSize * 2;
			}
		}
		
		half3 probeOffset = unpack_half3(ddgiProbeBuffer[probeIndex].offset);
		probeOffset *= probe_limit;
		// Discount sparse, randomly rotated samples and ignore sub-cell jitter.
		const float3 delta = probeOffsetNew - probeOffset;
		const float confidence = saturate(ray_count / 64.0);
		const float deadband = probeOffsetDistance * 0.025;
		if (dot(delta, delta) > sqr(deadband))
		{
			probeOffset += delta * (push.frameIndex == 0 ? 0.5 : 0.04 * confidence);
		}
		probeOffset = clamp(probeOffset, -probe_limit, probe_limit);
		probeOffset /= probe_limit;
		ddgiProbeBuffer[probeIndex].offset = pack_half3(probeOffset);
	}
#else

	if (GTid.x < DDGI_COLOR_RESOLUTION && GTid.y < DDGI_COLOR_RESOLUTION)
	{
		const uint idx = flatten2D(GTid.xy, DDGI_COLOR_RESOLUTION);
		const uint variance_data_index = probeIndex * DDGI_COLOR_RESOLUTION * DDGI_COLOR_RESOLUTION + idx;
		DDGIVarianceData varianceData = varianceBuffer[variance_data_index].load();
		if (push.frameIndex == 0)
		{
			varianceData = (DDGIVarianceData)0;
			varianceData.mean = result;
			varianceData.shortMean = result;
			varianceData.inconsistency = 1;
		}
		// With very few rays a lobe can be empty. Preserve its estimate
		// until the next observation instead of inserting black.
		if (total_weight > WEIGHT_EPSILON)
			MultiscaleMeanEstimator(result, varianceData, push.blendSpeed);
		varianceBuffer[variance_data_index].store(varianceData);
		result = varianceData.mean;

		shared_r[GTid.x][GTid.y] = result.r;
		shared_g[GTid.x][GTid.y] = result.g;
		shared_b[GTid.x][GTid.y] = result.b;
	}

	GroupMemoryBarrierWithGroupSync();

	if (groupIndex == 0)
	{
		SH::L1_RGB radiance = SH::L1_RGB::Zero();
		for (int x = 0; x < RESOLUTION; ++x)
		{
			for (int y = 0; y < RESOLUTION; ++y)
			{
				const half3 direction = decode_oct(((half2(x, y) + 0.5) / RESOLUTION) * 2 - 1);
				half3 value = half3(shared_r[x][y], shared_g[x][y], shared_b[x][y]);
				radiance = SH::Add(radiance, SH::ProjectOntoL1_RGB(direction, value));
			}
		}
		radiance = SH::Multiply(radiance, rcp(RESOLUTION * RESOLUTION * SPHERE_SAMPLING_PDF));
		ddgiProbeBuffer[probeIndex].radiance = radiance.Pack();
		
		//draw_line(ddgi_probe_position(probeCoord), ddgi_probe_position(probeCoord) + OptimalLinearDirection(radiance));
	}
	
#endif // DDGI_UPDATE_DEPTH
}

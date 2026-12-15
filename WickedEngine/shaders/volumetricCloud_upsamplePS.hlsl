#include "globals.hlsli"
#include "ShaderInterop_Postprocess.h"
#ifdef MSAA
#include "raytracingHF.hlsli"
#endif // MSAA

PUSHCONSTANT(postprocess, PostProcess);

Texture2D<float4> cloud_current : register(t0);
Texture2D<float2> cloud_depth_current : register(t1);
#ifdef MSAA
Texture2DMS<uint> input_primitiveID : register(t2);
#endif // MSAA

static const int UPSAMPLE_SAMPLE_RADIUS = 1;

#define GAUSSIAN_SIGMA_SPATIAL 0.5
#define GAUSSIAN_SIGMA_RANGE 1000.0

float Gaussian(float x, float sigma)
{
	return exp(-x * x / (2.0 * sigma * sigma));
}

#ifdef MSAA
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD, out uint coverage : SV_Coverage) : SV_Target
#else
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
#endif // MSAA
{
	const uint2 pixel = pos.xy;
	float depth = texture_depth[pixel];

#ifdef MSAA
	uint2 prim_dim;
	uint sampleCount;
	input_primitiveID.GetDimensions(prim_dim.x, prim_dim.y, sampleCount);
	const uint prim0 = input_primitiveID.Load(pixel, 0);

	[branch]
	if (postprocess.params1.x == 0)
	{
		// Pass 1: shade all MSAA samples matching sample 0 (uses already-resolved depthBuffer_Copy)
		coverage = 1u;
		for (uint sam = 1; sam < sampleCount; ++sam)
		{
			if (input_primitiveID.Load(pixel, sam) == prim0)
			{
				coverage |= 1u << sam;
			}
		}
	}
	else
	{
		// Pass 2: shade remaining MSAA edge samples that differ from sample 0
		coverage = 0;
		uint prim_other = 0;
		bool found_other = false;
		for (uint sam = 1; sam < sampleCount; ++sam)
		{
			uint prim = input_primitiveID.Load(pixel, sam);
			if (prim != prim0)
			{
				coverage |= 1u << sam;
				if (!found_other)
				{
					prim_other = prim;
					found_other = true;
				}
			}
		}
		if (coverage == 0)
		{
			discard;
		}
		depth = 0.0;
		[branch]
		if (prim_other != 0)
		{
			PrimitiveID prim;
			prim.init();
			prim.unpack(prim_other);
			[branch]
			if (prim.instanceIndex < GetScene().instanceCount)
			{
				ShaderMeshInstance inst = load_instance(prim.instanceIndex);
				uint geometryIndex = inst.geometryOffset + prim.subsetIndex;
				[branch]
				if (geometryIndex < GetScene().geometryCount)
				{
					ShaderGeometry geometry = load_geometry(geometryIndex);
					[branch]
					if (geometry.vb_pos_wind >= 0 && (geometry.vb_clu >= 0 || geometry.ib >= 0))
					{
						const uint3 tri = prim.tri();
						Buffer<float4> buf = bindless_buffers_float4[NonUniformResourceIndex(descriptor_index(geometry.vb_pos_wind))];
						float3 P0 = mul(inst.transform.GetMatrix(), float4(buf[tri.x].xyz, 1)).xyz;
						float3 P1 = mul(inst.transform.GetMatrix(), float4(buf[tri.y].xyz, 1)).xyz;
						float3 P2 = mul(inst.transform.GetMatrix(), float4(buf[tri.z].xyz, 1)).xyz;
						RayDesc ray = CreateCameraRay(pixel);
						float hit_depth;
						bool is_backface;
						compute_barycentrics(ray.Origin, ray.Direction, P0, P1, P2, hit_depth, is_backface);
						float3 P = ray.Origin + ray.Direction * hit_depth;
						float4 tmp = mul(GetCamera().view_projection, float4(P, 1));
						tmp.xyz /= max(0.0001, tmp.w);
						depth = saturate(tmp.z);
					}
				}
			}
		}
	}
#endif // MSAA
	
	const uint2 reprojectionCoord = pixel / 2;
	
	const float2 reprojectionResolution = postprocess.params0.xy;
	const float2 reprojectionTexelSize = postprocess.params0.zw;

	float3 depthWorldPosition = reconstruct_position(uv, depth);
	float tToDepthBuffer = length(depthWorldPosition - GetCamera().position);
	
	// If sky, set distance to infinite
	const bool is_sky = (depth == 0.0);
	tToDepthBuffer = is_sky ? FLT_MAX : tToDepthBuffer;

	// Adapted from upsample_bilateral_float4CS:
	
	const float2 uv00 = uv - reprojectionTexelSize * 0.5;
	const float2 uv10 = float2(uv00.x + reprojectionTexelSize.x, uv00.y);
	const float2 uv01 = float2(uv00.x, uv00.y + reprojectionTexelSize.y);
	const float2 uv11 = float2(uv00.x + reprojectionTexelSize.x, uv00.y + reprojectionTexelSize.y);

	const float4 lineardepth_lowres = float4(
		cloud_depth_current.SampleLevel(sampler_point_clamp, uv00, 0).g,
		cloud_depth_current.SampleLevel(sampler_point_clamp, uv10, 0).g,
		cloud_depth_current.SampleLevel(sampler_point_clamp, uv01, 0).g,
		cloud_depth_current.SampleLevel(sampler_point_clamp, uv11, 0).g
	);

	const float4 depthDiff = abs(tToDepthBuffer - lineardepth_lowres);	
	float depthDiffMax = max(max(depthDiff.x, depthDiff.y), max(depthDiff.z, depthDiff.w));
	
	half4 result = 0;
	
	[branch]
	if (depthDiffMax < tToDepthBuffer * 0.2)
	{
		// small error, take bilinear sample:
		result = cloud_current.SampleLevel(sampler_linear_clamp, uv, 0);
	}
	else
	{
		// large error, calculate weight and color depending on depth difference with gaussian configuration
		half4 color = 0;
		float weightSum = 0; // Note: weights need full precision on Nvidia Vulkan!
				
		[unroll]
		for (int y = -UPSAMPLE_SAMPLE_RADIUS; y <= UPSAMPLE_SAMPLE_RADIUS; y++)
		{
			[unroll]
			for (int x = -UPSAMPLE_SAMPLE_RADIUS; x <= UPSAMPLE_SAMPLE_RADIUS; x++)
			{
				int2 offset = int2(x, y);
			
				int2 neighborReprojectionCoord = reprojectionCoord + offset;
				float2 neighborReprojectionUV = (neighborReprojectionCoord + 0.5) / reprojectionResolution;
			
				half4 cloudResult = cloud_current.SampleLevel(sampler_linear_clamp, neighborReprojectionUV, 0);
				float cloudDepth = cloud_depth_current[neighborReprojectionCoord].g;
				
				float spatialWeight = Gaussian(length(float2(offset)), GAUSSIAN_SIGMA_SPATIAL);
				float depthDelta = (is_sky && (isinf(cloudDepth) || cloudDepth >= FLT_MAX * 0.5)) ? 0.0 : abs(tToDepthBuffer - cloudDepth);
				float rangeWeight = Gaussian(depthDelta, GAUSSIAN_SIGMA_RANGE);
				float weight = spatialWeight * rangeWeight;
				
				color += cloudResult * weight;
				weightSum += weight;
			}
		}

		if (weightSum > 0)
		{
			result = color / weightSum;
		}
	}

	return result;
}

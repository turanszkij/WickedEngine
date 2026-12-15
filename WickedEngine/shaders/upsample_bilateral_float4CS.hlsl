#include "globals.hlsli"
#include "ShaderInterop_Postprocess.h"
#if defined(USE_PIXELSHADER) && defined(MSAA)
#include "raytracingHF.hlsli"
#endif // USE_PIXELSHADER && MSAA

#ifndef UPSAMPLE_FORMAT
#define UPSAMPLE_FORMAT half4
#endif // UPSAMPLE_FORMAT

PUSHCONSTANT(postprocess, PostProcess);

Texture2D<UPSAMPLE_FORMAT> input : register(t0);
Texture2D<float> input_depth_high : register(t1);
Texture2D<float> input_depth_low : register(t2);
#if defined(USE_PIXELSHADER) && defined(MSAA)
Texture2DMS<uint> input_primitiveID : register(t3);
#endif // USE_PIXELSHADER && MSAA

static const float2 offsets[] = {
	float2(-0.5, -0.5),
	float2(0.5, -0.5),
	float2(-0.5, 0.5),
	float2(0.5, 0.5),
};

// Note: this post process can be either a pixel shader or compute shader, depending on use case

#ifdef USE_PIXELSHADER
// Run this post process as pixel shader:
#ifdef MSAA
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD, out uint coverage : SV_Coverage) : SV_TARGET
#else
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_TARGET
#endif // MSAA
{
	const uint2 pixel = pos.xy;
#else
// Run this post process as compute shader:
RWTexture2D<UPSAMPLE_FORMAT> output : register(u0);
[numthreads(POSTPROCESS_BLOCKSIZE, POSTPROCESS_BLOCKSIZE, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
	const uint2 pixel = DTid.xy;
	const float2 uv = (pixel + 0.5f) * postprocess.resolution_rcp;
#endif // USE_PIXELSHADER

	const float threshold = postprocess.params0.x;
	const uint lowres_depthchain_mip = uint(postprocess.params0.w);
	const float2 lowres_size = postprocess.params1.xy;
	const float2 lowres_texel_size = postprocess.params1.zw;

	float depth_highres = input_depth_high[pixel];

#if defined(USE_PIXELSHADER) && defined(MSAA)
	uint2 prim_dim;
	uint sampleCount;
	input_primitiveID.GetDimensions(prim_dim.x, prim_dim.y, sampleCount);
	const uint prim0 = input_primitiveID.Load(pixel, 0);

	[branch]
	if (postprocess.params0.y == 0)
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
		depth_highres = 0.0;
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
						depth_highres = saturate(tmp.z);
					}
				}
			}
		}
	}
#endif // USE_PIXELSHADER && MSAA

	const float lineardepth_highres = compute_lineardepth(depth_highres);
	
	UPSAMPLE_FORMAT color = 0;
	half sum = 0;

	int2 lowres_pixel = int2(float2(pixel) * postprocess.params0.w);

	for(uint i = 0; i < 4; ++i)
	{
		const float2 sample_uv = uv + offsets[i] * lowres_texel_size;
		const float4 zzzz = compute_lineardepth(input_depth_low.GatherRed(sampler_linear_clamp, sample_uv));
		const half4 wwww = max(0.001, 1 - saturate(abs(zzzz - lineardepth_highres) * threshold));
		const half4 rrrr = input.GatherRed(sampler_linear_clamp, sample_uv);
		const half4 gggg = input.GatherGreen(sampler_linear_clamp, sample_uv);
		const half4 bbbb = input.GatherBlue(sampler_linear_clamp, sample_uv);
		const half4 aaaa = input.GatherAlpha(sampler_linear_clamp, sample_uv);
		
		float2 sam_pixel = sample_uv * lowres_size + (-0.5 + 1.0 / 512.0); // (1.0 / 512.0) correction is described here: https://www.reedbeta.com/blog/texture-gathers-and-coordinate-precision/
		half2 sam_pixel_frac = frac(sam_pixel);

		color += (UPSAMPLE_FORMAT)half4(
			bilinear(rrrr * wwww, sam_pixel_frac),
			bilinear(gggg * wwww, sam_pixel_frac),
			bilinear(bbbb * wwww, sam_pixel_frac),
			bilinear(aaaa * wwww, sam_pixel_frac)
		);
		
		half weight = bilinear(wwww, sam_pixel_frac);
		sum += weight;
	}
	
	if(sum > 0)
	{
		color /= sum;
	}

#ifdef USE_PIXELSHADER
	return color;
#else
	output[DTid.xy] = color;
#endif // USE_PIXELSHADER
}

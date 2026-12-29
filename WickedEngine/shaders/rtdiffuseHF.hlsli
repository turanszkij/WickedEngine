#ifndef WI_RTDIFFUSE_HF
#define WI_RTDIFFUSE_HF
#include "globals.hlsli"
#include "stochasticSSRHF.hlsli"

// Visit all samples in a 2x2 or 4x4 block, independently of the ray direction.
// Round the trace extent up and clamp the last partial block to the viewport.
uint2 DiffuseSamplePixel(uint2 coord, uint scale, uint frame)
{
	uint2 offset = uint2(frame & 1, (frame ^ (frame >> 1)) & 1);
	if (scale == 4)
	{
		offset = offset * 2 + uint2((frame >> 2) & 1, ((frame >> 2) ^ (frame >> 3)) & 1);
	}
	return min(coord * scale + (scale == 1 ? 0 : offset), GetInternalResolution() - 1);
}

// Keep the guide for each history texel with its radiance. Four bytes:
// FP16 square root of view depth, two 6-bit octahedral normal coordinates and a 4-bit age.
// Zero age marks an invalid sample (including the sky).
uint PackDiffuseHistory(float depth, float2 normal, uint age)
{
	uint2 n = uint2(round(saturate(normal) * 63));
	return f32tof16(sqrt(depth)) | (n.x << 16) | (n.y << 22) | (age << 28);
}

float DiffuseHistoryDepth(uint packed)
{
	// Square-root encoding extends the range past 65504 world units.
	return sqr(f16tof32(packed & 0xFFFF));
}

float3 DiffuseHistoryNormal(uint packed)
{
	return decode_normal(float2((packed >> 16) & 63, (packed >> 22) & 63) / 63.0);
}

// Suppress reuse across creases and depth discontinuities.
float DiffuseGeometryWeight(float3 N, float depth, float3 sampleN, float sampleDepth)
{
	float normalWeight = saturate((dot(N, sampleN) - 0.8) * 5);
	float depthWeight = saturate(1 - abs(depth - sampleDepth) / max(depth * 0.04, 0.001));
	return sqr(normalWeight * depthWeight);
}

#ifdef RTAPI
static const uint batchStride = 64 * 64 + 16;

// Draw triangle samples in proportion to estimated emitted power.
uint chooseLight(ByteAddressBuffer table, float x, uint count)
{
	uint lo = 0, hi = count - 1;
	while (lo < hi)
	{
		uint mid = (lo + hi) / 2;
		if (asfloat(table.Load(mid * batchStride)) <= x)
			lo = mid + 1;
		else
			hi = mid;
	}
	if (lo > 0)
		x -= asfloat(table.Load((lo - 1) * batchStride));
	uint batch = lo * batchStride + 16;
	// Subtraction of adjacent FP32 batch prefixes loses low bits.
	x = clamp(x, 0, asfloat(table.Load(batch + 64 * 64 - 4) - 1));
	uint index = 0;
	[unroll]
	for (uint stride = 32; stride > 0; stride >>= 1)
	{
		if (asfloat(table.Load(batch + (index + stride) * 64 - 4)) <= x)
			index += stride;
	}
	return batch + index * 64;
}

float lightVisibility(float3 origin, float3 target)
{
	float3 delta = target - origin;
	float dist = length(delta);
	if (dist <= 0.004)
		return 0;
	RayDesc ray;
	ray.Origin = origin;
	ray.Direction = delta / dist;
	ray.TMin = 0.001;
	ray.TMax = dist - 0.002;
	float visibility = 1;
	wiRayQuery query;
	query.TraceRayInline(scene_acceleration_structure, RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES, 1, ray);
	while (query.Proceed())
	{
		PrimitiveID id;
		id.init();
		id.instanceIndex = query.CandidateInstanceID();
		id.primitiveIndex = query.CandidatePrimitiveIndex();
		id.subsetIndex = query.CandidateGeometryIndex();
		Surface s;
		s.init();
		s.V = -ray.Direction;
		s.hit_depth = query.CandidateTriangleRayT();
		if (!s.load(id, query.CandidateTriangleBarycentrics()) || !s.material.IsCastingShadow())
			continue;

		// Treat thin layers as partial coverage. Only the covered part
		// attenuates the shadow ray, including the transmission texture.
		if (s.material.IsAdditive())
			continue;
		if (s.material.IsTransparent())
		{
			visibility *= lerp(1, saturate(s.transmission), saturate(s.opacity));
		}
		else if (s.opacity >= 0.5)
			query.CommitNonOpaqueTriangleHit();
	}
	return query.CommittedStatus() == COMMITTED_NOTHING ? visibility : 0;
}

// Select one direction from stratified proposals, then trace one visibility ray.
float3 meshLighting(float3 P, float3 N, float total, uint proposals, float shift, inout RNG rng, out float3 incident)
{
	incident = 0;
	ByteAddressBuffer table = bindless_buffers[descriptor_index((uint)postprocess.params1.w)];
	float sum = 0;
	uint emission = 0;
	float3 target = 0;
	[loop]
	for (uint i = 0; i < proposals; ++i)
	{
		float x = (i + shift) * (total / proposals);
		uint offset = chooseLight(table, min(x, asfloat(asuint(total) - 1)), (uint)postprocess.params1.y);
		uint4 data = table.Load4(offset);
		float2 uv = rng.next_float2();
		if (uv.x + uv.y > 1)
			uv = 1 - uv;
		uint sampleColor = table.Load(offset + 28);
		[branch]
		if (data.w & 0x40000000u)
		{
			uint4 weights = (sampleColor >> uint4(0, 8, 16, 24)) & 255u;
			uint sumWeight = max(1u, dot(weights, uint4(1, 1, 1, 1)));
			uint pick = min(sumWeight - 1, uint(rng.next_float() * sumWeight));
			uint child = uint(pick >= weights.x) + uint(pick >= weights.x + weights.y)
				+ uint(pick >= weights.x + weights.y + weights.z);
			uv = child == 3 ? (1 - uv) * 0.5 : (uv + float2(child & 1, child >> 1)) * 0.5;
			sampleColor = table.Load(offset + 44 + child * 4);
		}
		float3 pointOnLight = asfloat(data.xyz) + uv.x * asfloat(table.Load3(offset + 16)) + uv.y * asfloat(table.Load3(offset + 32));
		float3 delta = pointOnLight - P;
		float dist2 = max(1e-6, dot(delta, delta));
		float3 L = delta * rsqrt(dist2);
		float cosine = dot(unpack_unitvector(data.w), -L);
		float facing = (data.w & 0x80000000u) != 0 ? abs(cosine) : saturate(cosine);
		float weight = saturate(dot(N, L)) * facing / dist2;
		sum += weight;
		if (rng.next_float() * sum < weight)
		{
			emission = sampleColor;
			target = pointOnLight;
		}
	}
	if (sum <= 0)
		return 0;
	float visibility = lightVisibility(P + N * 0.002, target);
	if (visibility <= 0)
		return 0;
	incident = normalize(target - P);
	return visibility * Unpack_R11G11B10_FLOAT(emission) * (sum * total / (PI * proposals));
}

float meshPower()
{
	if (postprocess.params1.y <= 0)
		return 0;
	ByteAddressBuffer table = bindless_buffers[descriptor_index((uint)postprocess.params1.w)];
	float power = asfloat(table.Load(((uint)postprocess.params1.y - 1) * batchStride));
	return isfinite(power) ? power : 0;
}

// At a secondary hit the probe and the visibility ray estimate overlapping
// diffuse energy. Replace the unresolved fraction instead of adding both.
// Evaluate the directional specular response at the selected point too.
void secondaryMeshLighting(Surface surface, float total, float fraction, float gloss, inout RNG rng, inout Lighting lighting)
{
	float3 L;
	float shift = rng.next_float();
	float3 E = PI * meshLighting(surface.P, surface.N, total, 2, shift, rng, L);
	if (any(E > 0))
	{
		SurfaceToLight sl;
		sl.create(surface, L);
		// Avoid unbounded GGX peaks on a second smooth surface.
		// Its unresolved specular lobe is already handled by the environment.
		float3 incident = gloss * E / max(0.001, sl.NdotL);
		lighting.direct.diffuse += fraction * incident * BRDF_GetDiffuse(surface, sl);
		lighting.direct.specular += smoothstep(0.1, 0.35, surface.roughness) * min(64512.0, incident * BRDF_GetSpecular(surface, sl));
	}
}
#endif
#endif

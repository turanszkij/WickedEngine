#define TEXTURE_SLOT_NONUNIFORM
#include "globals.hlsli"

struct LightBatches
{
	int ranges;
	uint offset;
	uint count;
	uint scan;
};
PUSHCONSTANT(push, LightBatches);
RWByteAddressBuffer samples : register(u0);

// A batch contains 64 triangle records (64 bytes each) and a 16-byte header.
// Sample positions are drawn per receiver, so a moving bright point cannot
// modulate an entire wall at once.
static const uint batchStride = 64 * 64 + 16;
groupshared float partial[64];

float prefix(float value, uint lane)
{
	partial[lane] = value;
	GroupMemoryBarrierWithGroupSync();
	[unroll]
	for (uint step = 1; step < 64; step *= 2)
	{
		float left = lane >= step ? partial[lane - step] : 0;
		GroupMemoryBarrierWithGroupSync();
		value += left;
		partial[lane] = value;
		GroupMemoryBarrierWithGroupSync();
	}
	return value;
}

float sampleTriangle(uint4 range, uint lane, uint address)
{
	if (lane >= range.w)
		return 0;
	ShaderMeshInstance inst = load_instance(range.x);
	ShaderGeometry geo = load_geometry(inst.geometryOffset + range.y);
	if (inst.layerMask == 0 || geo.ib < 0 || geo.vb_pos_wind < 0 || geo.materialIndex >= GetScene().materialCount)
		return 0;
	ShaderMaterial mat = load_material(geo.materialIndex);
	PrimitiveID id;
	id.init();
	id.instanceIndex = range.x;
	id.subsetIndex = range.y;
	id.primitiveIndex = range.z + lane;
	uint3 vertices = id.tri();
	float3 positions[3];
	float4 texcoord[3];
	[unroll]
	for (uint k = 0; k < 3; ++k)
	{
		float3 v = bindless_buffers_float4[descriptor_index(geo.vb_pos_wind)][vertices[k]].xyz;
		positions[k] = mul(inst.transform.GetMatrix(), float4(v, 1)).xyz;
		texcoord[k] = 0;
		if (geo.vb_uvs >= 0 && mat.textures[EMISSIVEMAP].IsValid())
			texcoord[k] = bindless_buffers_float4[descriptor_index(geo.vb_uvs)][vertices[k]];
	}

	float3 base = float3(mat.GetEmissive()) * inst.GetEmissive();
	float3 color = base;
	float3 pieces[4];
	bool split = false;
	if (mat.textures[EMISSIVEMAP].IsValid())
	{
		// Estimate emitted radiance in texture space. A receiver's roughness
		// and distance must not change the power or color of the light.
		SamplerState sam = bindless_samplers[descriptor_index(mat.sampler_descriptor)];
		uint2 size;
		mat.textures[EMISSIVEMAP].GetTexture().GetDimensions(size.x, size.y);
		float2 p[3];
		[unroll]
		for (uint i = 0; i < 3; ++i)
		{
			texcoord[i] = lerp(geo.uv_range_min.xyxy, geo.uv_range_max.xyxy, texcoord[i]);
			texcoord[i].xy = mad(texcoord[i].xy, mat.texMulAdd.xy, mat.texMulAdd.zw);
			p[i] = (mat.textures[EMISSIVEMAP].GetUVSet() == 0 ? texcoord[i].xy : texcoord[i].zw) * size;
		}
		float2 x = p[1] - p[0];
		float2 y = p[2] - p[0];
		float area = abs(x.x * y.y - x.y * y.x) * 0.5;
		float span2 = max(dot(x - y, x - y), max(dot(x, x), dot(y, y)));
		float footprint = max(area, span2 * 0.25);
		uint divisions = footprint > 16 ? 4 : (footprint > 1 ? 2 : 1);
		uint count = divisions * divisions;
		float lod = 0.5 * log2(max(1.0, footprint / (4 * count)));
		float3 lo = FLT_MAX, hi = 0;
		color = 0;
		// Four equal-area children. The centre child has reversed UV axes.
		[unroll]
		for (uint child = 0; child < 4; ++child)
		{
			float3 sum = 0;
			[loop]
			for (uint j = 0; j < count; ++j)
			{
				float2 b = (float2(j % divisions, j / divisions) + 1.0 / 3.0) / divisions;
				if (b.x + b.y > 1)
					b = 1 - b;
				b = child == 3 ? (1 - b) * 0.5 : (b + float2(child & 1, child >> 1)) * 0.5;
				float4 uv = texcoord[0] + b.x * (texcoord[1] - texcoord[0]) + b.y * (texcoord[2] - texcoord[0]);
				float4 texel = mat.textures[EMISSIVEMAP].SampleLevel(sam, uv, lod);
				sum += texel.rgb * texel.a;
			}
			pieces[child] = base * (sum / count);
			color += pieces[child] * 0.25;
			lo = min(lo, pieces[child]);
			hi = max(hi, pieces[child]);
		}
		split = any(hi - lo > hi * 0.125);
	}
	float3 normal = cross(positions[1] - positions[0], positions[2] - positions[0]);
	float intensity = dot(color, float3(0.2126, 0.7152, 0.0722));
	float power = length(normal) * 0.5 * intensity;
	if (!isfinite(power) || power <= 0)
		return 0;
	// Match the mesh winding under mirrored transforms. The packed
	// normal occupies three bytes, leaving the high bit for sidedness.
	float3 outward = determinant((float3x3)inst.transformRaw.GetMatrix()) < 0 ? normal : -normal;
	uint packed = pack_unitvector(normalize(outward));
	if (mat.IsDoubleSided())
		packed |= 0x80000000u;
	// One conditional distribution per nonuniform triangle. Store relative
	// emission divided by the actual quantized PDF, so tiny lights survive
	// quantization and the expectation is the area-weighted average.
	uint emission = Pack_R11G11B10_FLOAT(color / intensity);
	if (split)
	{
		packed |= 0x40000000u;
		uint4 weights;
		[unroll]
		for (uint i = 0; i < 4; ++i)
			weights[i] = uint(ceil(63 * dot(pieces[i], float3(0.2126, 0.7152, 0.0722)) / intensity));
		uint scale = dot(weights, uint4(1, 1, 1, 1));
		uint4 normalized;
		[unroll]
		for (uint k = 0; k < 4; ++k)
			normalized[k] = Pack_R11G11B10_FLOAT((pieces[k] / intensity) * (0.25 * scale / max(1u, weights[k])));
		samples.Store4(address + 44, normalized);
		emission = weights.x | (weights.y << 8) | (weights.z << 16) | (weights.w << 24);
	}
	samples.Store4(address, uint4(asuint(positions[0]), packed));
	samples.Store4(address + 16, uint4(asuint(positions[1] - positions[0]), emission));
	samples.Store3(address + 32, asuint(positions[2] - positions[0]));
	return power;
}

[numthreads(64, 1, 1)]
void main(uint3 group : SV_GroupID, uint lane : SV_GroupIndex)
{
	if (push.scan == 0)
	{
		uint4 range = bindless_buffers[descriptor_index(push.ranges)].Load4(push.offset + group.x * 16);
		uint address = group.x * batchStride + 16 + lane * 64;
		float power = sampleTriangle(range, lane, address);
		samples.Store(address + 60, asuint(prefix(power, lane)));
	}
	else
	{
		float base = 0;
		for (uint i = 0; i < push.count; i += 64)
		{
			uint batch = i + lane;
			float power = 0;
			if (batch < push.count)
				power = asfloat(samples.Load((batch + 1) * batchStride - 4));
			float sum = prefix(power, lane);
			if (batch < push.count)
				samples.Store(batch * batchStride, asuint(base + sum));
			base += partial[63];
			GroupMemoryBarrierWithGroupSync();
		}
	}
}

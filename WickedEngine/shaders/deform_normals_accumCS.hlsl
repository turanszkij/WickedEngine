#include "globals.hlsli"

PUSHCONSTANT(push, DeformNormalsPushConstants);

[numthreads(64, 1, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
	const uint triID = DTid.x;
	if (triID >= push.count)
		return;

	if (push.ib < 0 || push.so_pos < 0 || push.deform_uav < 0)
		return;

	Buffer<uint> ib = bindless_buffers_uint[descriptor_index(push.ib)];
	Buffer<float4> so_pos = bindless_buffers_float4[descriptor_index(push.so_pos)];
	RWByteAddressBuffer deform = bindless_rwbuffers[descriptor_index(push.deform_uav)];

	const uint base = push.indexOffset + triID * 3;
	const uint i0 = ib[base + 0];
	const uint i1 = ib[base + 1];
	const uint i2 = ib[base + 2];

	const float3 p0 = so_pos[i0].xyz;
	const float3 p1 = so_pos[i1].xyz;
	const float3 p2 = so_pos[i2].xyz;

	float3 faceN = cross(p2 - p0, p1 - p0);
	float len = length(faceN);
	if (len <= 1e-8)
		return;
	faceN /= len;

	int3 q = int3(round(faceN * 16384.0));
	const uint accum_offset = push.vertexCount * 4;

	deform.InterlockedAdd(accum_offset + (i0 * 3 + 0) * 4, q.x);
	deform.InterlockedAdd(accum_offset + (i0 * 3 + 1) * 4, q.y);
	deform.InterlockedAdd(accum_offset + (i0 * 3 + 2) * 4, q.z);

	deform.InterlockedAdd(accum_offset + (i1 * 3 + 0) * 4, q.x);
	deform.InterlockedAdd(accum_offset + (i1 * 3 + 1) * 4, q.y);
	deform.InterlockedAdd(accum_offset + (i1 * 3 + 2) * 4, q.z);

	deform.InterlockedAdd(accum_offset + (i2 * 3 + 0) * 4, q.x);
	deform.InterlockedAdd(accum_offset + (i2 * 3 + 1) * 4, q.y);
	deform.InterlockedAdd(accum_offset + (i2 * 3 + 2) * 4, q.z);
}

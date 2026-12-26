#include "globals.hlsli"

PUSHCONSTANT(push, DeformNormalsPushConstants);

[numthreads(64, 1, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
	const uint vertexID = DTid.x;
	if (vertexID >= push.count)
		return;

	if (push.so_nor < 0 || push.deform_uav < 0)
		return;

	RWByteAddressBuffer deform = bindless_rwbuffers[descriptor_index(push.deform_uav)];
	const uint addr = push.vertexCount * 4 + vertexID * 12;
	int3 q = asint(deform.Load3(addr));
	deform.Store3(addr, uint3(0, 0, 0)); // clear for next frame
	if (!any(q))
		return;

	float3 N = normalize(float3(q));
	bindless_rwbuffers_float4[descriptor_index(push.so_nor)][vertexID] = float4(N, 0);

	[branch]
	if (push.so_tan >= 0 && push.vb_tan >= 0)
	{
		float4 T = bindless_buffers_half4[descriptor_index(push.vb_tan)][vertexID];
		float3 orthoT = T.xyz - N * dot(N, T.xyz);
		float tlen = length(orthoT);
		bindless_rwbuffers_float4[descriptor_index(push.so_tan)][vertexID] = tlen > 1e-6 ? float4(orthoT / tlen, T.w) : T;
	}
}

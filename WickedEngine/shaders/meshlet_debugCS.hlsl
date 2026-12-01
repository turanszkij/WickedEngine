#include "globals.hlsli"
#include "ShaderInterop_Postprocess.h"

PUSHCONSTANT(postprocess, PostProcess);

Texture2D<uint2> input : register(t0);

RWTexture2D<float4> output : register(u0);

[numthreads(POSTPROCESS_BLOCKSIZE, POSTPROCESS_BLOCKSIZE, 1)]
void main(uint2 DTid : SV_DispatchThreadID)
{
	const uint2 primitiveID = input[DTid];

	if (any(primitiveID))
	{
		PrimitiveID prim;
		prim.init();
		prim.unpack(primitiveID);
		ShaderMeshInstance inst = load_instance(prim.instanceIndex);
		ShaderGeometry geometry = load_geometry(inst.geometryOffset + prim.subsetIndex);
		const bool clustered = geometry.vb_clu >= 0 && geometry.tessellation_factor == 0;
		const uint meshlet = clustered ? (prim.primitiveIndex >> 7u) : (geometry.meshletOffset + prim.primitiveIndex / MESHLET_TRIANGLE_COUNT);
		output[DTid.xy] = float4(random_color(prim.instanceIndex * 2654435761u + meshlet), 1);
	}
}

#include "globals.hlsli"

static const uint THREADCOUNT = 64;

struct PushConstantsMeshletPrepare
{
	int instances;
	uint instance_offset;
	uint startInstance;
};
PUSHCONSTANT(push, PushConstantsMeshletPrepare);

RWStructuredBuffer<ShaderMeshInstance> output_instances : register(u0);
RWStructuredBuffer<ShaderMeshlet> output_meshlets : register(u1);
RWStructuredBuffer<uint> counterBuffer : register(u2);

groupshared uint globalMeshletOffset;

[numthreads(1, THREADCOUNT, 1)]
void main(uint3 DTid : SV_DispatchThreadID, uint3 Gid : SV_GroupID, uint groupIndex : SV_GroupIndex)
{
	const uint instanceIndex = bindless_buffers[descriptor_index(push.instances)].Load(push.instance_offset + (push.startInstance + Gid.x) * sizeof(uint));
	ShaderMeshInstance inst = output_instances[instanceIndex];
	if (inst.meshletCount == 0)
		return;
	const float dist2 = distance_squared(GetCamera().position, inst.center);
	const bool distance_culled = dist2 > sqr(inst.fadeDistance + inst.radius);
	if (distance_culled)
		return;

	if (groupIndex == 0)
	{
		InterlockedAdd(counterBuffer[0], inst.meshletCount, globalMeshletOffset);
		output_instances[instanceIndex].meshletOffset = globalMeshletOffset;
	}
	GroupMemoryBarrierWithGroupSync();
	
	ShaderGeometry mesh = load_geometry(inst.baseGeometryOffset);

	for (uint i = 0; i < inst.baseGeometryCount; ++i)
	{
		uint geometryIndex = inst.baseGeometryOffset + i;
		ShaderGeometry geometry = load_geometry(geometryIndex);
		ShaderMaterial material = load_material(geometry.materialIndex);
		const uint materialIndex_shaderType = (geometry.materialIndex & 0xFFFFFF) | (material.GetShaderType() << 24u);
		for (uint j = groupIndex; j < geometry.meshletCount; j += THREADCOUNT)
		{
			ShaderMeshlet meshlet = (ShaderMeshlet)0;
			meshlet.instanceIndex = instanceIndex;
			meshlet.geometryIndex = geometryIndex;
			meshlet.materialIndex_shaderType = materialIndex_shaderType;

			if (mesh.vb_clu < 0 || mesh.tessellation_factor > 0)
			{
				meshlet.primitiveOffset = j * MESHLET_TRIANGLE_COUNT;
			}
			else
			{
				uint clusterID = geometry.meshletOffset + j - mesh.meshletOffset;
				meshlet.primitiveOffset = bindless_structured_cluster[descriptor_index(mesh.vb_clu)][clusterID].triangleOffset;
			}

			uint meshletIndex = globalMeshletOffset + geometry.meshletOffset + j;
			output_meshlets[meshletIndex] = meshlet;
		}
	}
}

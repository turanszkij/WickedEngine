#define OBJECTSHADER_COMPILE_MS
#define OBJECTSHADER_LAYOUT_COMMON
#define DISABLE_WIND
#include "globals.hlsli"
#include "objectHF.hlsli"

static const uint VOXELIZER_MS_GROUP_SIZE = 32;
static const uint VOXELIZER_MS_MAX_VERTICES = VOXELIZER_MS_GROUP_SIZE * 3;
static const uint VOXELIZER_MS_MAX_PRIMITIVES = VOXELIZER_MS_GROUP_SIZE;

// Note: centroid interpolation is used to avoid floating voxels in some cases
struct MSOutput
{
	float4 pos : SV_POSITION;
	centroid float4 uvsets : UVSETS;
	centroid float4 color : COLOR;
	centroid float3 N : NORMAL;
	centroid float3 P : POSITION3D;

#ifdef VOXELIZATION_CONSERVATIVE_RASTERIZATION_ENABLED
	nointerpolation float3 aabb_min : AABB_MIN;
	nointerpolation float3 aabb_max : AABB_MAX;
#endif // VOXELIZATION_CONSERVATIVE_RASTERIZATION_ENABLED
};

[outputtopology("triangle")]
[numthreads(VOXELIZER_MS_GROUP_SIZE, 1, 1)]
void main(
	uint3 Gid : SV_GroupID,
	uint groupIndex : SV_GroupIndex,
	out indices uint3 triangles[VOXELIZER_MS_MAX_PRIMITIVES],
	out vertices MSOutput verts[VOXELIZER_MS_MAX_VERTICES]
)
{
	ShaderGeometry geometry = GetMesh();
	const uint totalTriangles = geometry.indexCount / 3;
	const uint groupStartTriangle = Gid.x * VOXELIZER_MS_GROUP_SIZE;
	const uint groupTriangleCount = min(VOXELIZER_MS_GROUP_SIZE, totalTriangles > groupStartTriangle ? totalTriangles - groupStartTriangle : 0);

	SetMeshOutputCounts(groupTriangleCount * 3, groupTriangleCount);

	if (groupIndex >= groupTriangleCount)
		return;

	const uint triangleIndex = groupStartTriangle + groupIndex;
	const uint instanceID = Gid.y;

	Buffer<uint> indexBuffer = bindless_buffers_uint[descriptor_index(geometry.ib)];
	const uint startIndex = geometry.indexOffset + triangleIndex * 3;
	const uint indices[3] = {
		indexBuffer[startIndex + 0],
		indexBuffer[startIndex + 1],
		indexBuffer[startIndex + 2],
	};

	ShaderMaterial material = GetMaterial();

	VertexSurface surfaces[3];
	[unroll]
	for (uint i = 0; i < 3; ++i)
	{
		VertexInput input;
		input.vertexID = indices[i];
		input.instanceID = instanceID;
		surfaces[i].create(material, input);
	}

	VoxelClipMap clipmap = GetFrame().vxgi.clipmaps[g_xVoxelizer.clipmap_index];

	float3 facenormal = abs(surfaces[0].normal + surfaces[1].normal + surfaces[2].normal);
	uint maxi = facenormal[1] > facenormal[0] ? 1 : 0;
	maxi = facenormal[2] > facenormal[maxi] ? 2 : maxi;

#ifdef VOXELIZATION_CONSERVATIVE_RASTERIZATION_ENABLED
	float3 aabb_min = min(surfaces[0].position.xyz, min(surfaces[1].position.xyz, surfaces[2].position.xyz));
	float3 aabb_max = max(surfaces[0].position.xyz, max(surfaces[1].position.xyz, surfaces[2].position.xyz));
#endif // VOXELIZATION_CONSERVATIVE_RASTERIZATION_ENABLED

	MSOutput output[3];

	[unroll]
	for (uint i = 0; i < 3; ++i)
	{
		// World space -> Voxel grid space:
		output[i].pos.xyz = (surfaces[i].position.xyz - clipmap.center) / clipmap.voxelSize;

		// Project onto dominant axis:
		[flatten]
		if (maxi == 0)
		{
			output[i].pos.xyz = output[i].pos.zyx;
		}
		else if (maxi == 1)
		{
			output[i].pos.xyz = output[i].pos.xzy;
		}
	}

#ifdef VOXELIZATION_CONSERVATIVE_RASTERIZATION_ENABLED
	// Expand triangle to get fake Conservative Rasterization:
	float2 side0N = normalize(output[1].pos.xy - output[0].pos.xy);
	float2 side1N = normalize(output[2].pos.xy - output[1].pos.xy);
	float2 side2N = normalize(output[0].pos.xy - output[2].pos.xy);
	output[0].pos.xy += normalize(side2N - side0N);
	output[1].pos.xy += normalize(side0N - side1N);
	output[2].pos.xy += normalize(side1N - side2N);
#endif // VOXELIZATION_CONSERVATIVE_RASTERIZATION_ENABLED

	const uint baseVertex = groupIndex * 3;
	[unroll]
	for (uint i = 0; i < 3; ++i)
	{
		// Voxel grid space -> Clip space
		output[i].pos.xy *= GetFrame().vxgi.resolution_rcp;
		output[i].pos.zw = 1;

		// Append the rest of the parameters as is:
		output[i].color = surfaces[i].color;
		output[i].uvsets = surfaces[i].uvsets;
		output[i].N = surfaces[i].normal;
		output[i].P = surfaces[i].position.xyz;

#ifdef VOXELIZATION_CONSERVATIVE_RASTERIZATION_ENABLED
		output[i].aabb_min = aabb_min;
		output[i].aabb_max = aabb_max;
#endif // VOXELIZATION_CONSERVATIVE_RASTERIZATION_ENABLED

		verts[baseVertex + i] = output[i];
	}

	triangles[groupIndex] = uint3(baseVertex + 0, baseVertex + 1, baseVertex + 2);
}

#define OBJECTSHADER_LAYOUT_COMMON
#define DISABLE_WIND
#include "objectHF.hlsli"

struct VSOut
{
	float4 pos : SV_POSITION;
	float4 uvsets : UVSETS;
	float4 color : COLOR;
	float3 N : NORMAL;
	float3 P : POSITION3D;
};

VSOut main(VertexInput input)
{
	VertexSurface surface;
	surface.create(GetMaterial(), input);

	VSOut Out;
	Out.pos = surface.position;
	Out.color = surface.color;
	Out.uvsets = surface.uvsets;
	Out.N = surface.normal;
	Out.P = surface.position.xyz;

	return Out;
}


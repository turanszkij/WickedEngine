#define OBJECTSHADER_LAYOUT_COMMON
#define DISABLE_WIND
#include "objectHF.hlsli"

struct VSOut
{
	float4 pos : SV_POSITION;
	nointerpolation uint2 ids : TEXCOORD0;
};

VSOut main(VertexInput input)
{
	VertexSurface surface;
	surface.create(GetMaterial(), input);

	VSOut Out;
	Out.pos = mul(GetCamera().view_projection, surface.position);
	Out.ids = uint2(input.GetInstancePointer().GetInstanceIndex(), push.geometryIndex);
	return Out;
}

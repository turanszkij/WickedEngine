#define OBJECTSHADER_LAYOUT_COMMON
#define DISABLE_WIND
#include "objectHF.hlsli"

struct VSOut
{
	float4 pos : SV_POSITION;
};

VSOut main(VertexInput input)
{
	VertexSurface surface;
	surface.create(GetMaterial(), input);

	VSOut Out;
	Out.pos = mul(GetCamera().view_projection, surface.position);
	return Out;
}

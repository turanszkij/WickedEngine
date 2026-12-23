#ifndef WI_BRDF_HF
#define WI_BRDF_HF
#include "globals.hlsli"
#include "surfaceHF.hlsli"

// BRDF functions source: https://github.com/google/filament/blob/main/shaders/src/brdf.fs

half D_GGX(half roughness, highp float NoH, const float3 h)
{
	// Walter et al. 2007, "Microfacet Models for Refraction through Rough Surfaces"
	half oneMinusNoHSquared = 1.0 - NoH * NoH;

	half a = NoH * roughness;
	half k = roughness / (oneMinusNoHSquared + a * a);
	half d = k * k * (1.0 / PI);
	return saturateMediump(d);
}

half D_GGX_Anisotropic(float at, float ab, float ToH, float BoH, float NoH)
{
	// Burley 2012, "Physically-Based Shading at Disney"

	// The values at and ab are perceptualRoughness^2, a2 is therefore perceptualRoughness^4
	// The dot product below computes perceptualRoughness^8. We cannot fit in fp16 without clamping
	// the roughness to too high values so we perform the dot product and the division in fp32
	float a2 = at * ab;
	highp float3 d = float3(ab * ToH, at * BoH, a2 * NoH);
	highp float d2 = dot(d, d);
	half b2 = a2 / d2;
	return saturateMediump(a2 * b2 * b2 * (1.0 / PI));
}

half D_Charlie(half roughness, half NoH)
{
	// Estevez and Kulla 2017, "Production Friendly Microfacet Sheen BRDF"
	half invAlpha = 1.0 / roughness;
	half cos2h = NoH * NoH;
	half sin2h = max(1.0 - cos2h, 0.0078125); // 2^(-14/2), so sin2h^2 > 0 in fp16
	return saturateMediump((2.0 + invAlpha) * pow(sin2h, invAlpha * 0.5) / (2.0 * PI));
}

half V_SmithGGXCorrelated(half roughness, half NoV, half NoL)
{
	// Heitz 2014, "Understanding the Masking-Shadowing Function in Microfacet-Based BRDFs"
	half a2 = roughness * roughness;
	// TODO: lambdaV can be pre-computed for all the lights, it should be moved out of this function
	half lambdaV = NoL * sqrt((NoV - a2 * NoV) * NoV + a2);
	half lambdaL = NoV * sqrt((NoL - a2 * NoL) * NoL + a2);
	half v = 0.5 / (lambdaV + lambdaL);
	// a2=0 => v = 1 / 4*NoL*NoV   => min=1/4, max=+inf
	// a2=1 => v = 1 / 2*(NoL+NoV) => min=1/4, max=+inf
	// clamp to the maximum value representable in mediump
	return saturateMediump(v);
}

half V_SmithGGXCorrelated_Anisotropic(half at, half ab, half ToV, half BoV,
	half ToL, half BoL, half NoV, half NoL)
{
	// Heitz 2014, "Understanding the Masking-Shadowing Function in Microfacet-Based BRDFs"
	// TODO: lambdaV can be pre-computed for all the lights, it should be moved out of this function
	half lambdaV = NoL * length(half3(at * ToV, ab * BoV, NoV));
	half lambdaL = NoV * length(half3(at * ToL, ab * BoL, NoL));
	half v = 0.5 / (lambdaV + lambdaL);
	return saturateMediump(v);
}

half V_Kelemen(half LoH)
{
	// Kelemen 2001, "A Microfacet Based Coupled Specular-Matte BRDF Model with Importance Sampling"
	return saturateMediump(0.25 / (LoH * LoH));
}

half V_Neubelt(half NoV, half NoL)
{
	// Neubelt and Pettineo 2013, "Crafting a Next-gen Material Pipeline for The Order: 1886"
	return saturateMediump(1.0 / (4.0 * (NoL + NoV - NoL * NoV)));
}

half iorToF0(half transmittedIor, half incidentIor)
{
	return sqr((transmittedIor - incidentIor) / (transmittedIor + incidentIor));
}

half f0ToIor(half f0)
{
	half r = sqrt(f0);
	return (1.0 + r) / (1.0 - r);
}

struct SurfaceToLight
{
	highp float3 L;		// surface to light vector (normalized)
	highp float3 H;		// half-vector between view vector and light vector
	half NdotL;		// cos angle between normal and light direction
	half3 NdotL_sss;// NdotL with subsurface parameters applied
	highp float NdotH;		// cos angle between normal and half vector
	half LdotH;		// cos angle between light direction and half vector
	half VdotH;		// cos angle between view direction and half vector
	half3 F;		// fresnel term computed from VdotH

#ifdef ANISOTROPIC
	float TdotL;
	float BdotL;
	float TdotH;
	float BdotH;
#endif // ANISOTROPIC

	inline void create(in Surface surface, in highp float3 Lnormalized)
	{
		L = Lnormalized;
		H = normalize(L + surface.V);

		NdotL = dot(L, surface.N);

#ifdef BRDF_NDOTL_BIAS
		NdotL += BRDF_NDOTL_BIAS;
#endif // BRDF_NDOTL_BIAS

		NdotH = saturate(dot(surface.N, H));
		LdotH = saturate(dot(L, H));
		VdotH = saturate(dot(surface.V, H));

		F = F_Schlick(surface.f0, VdotH);

#ifdef ANISOTROPIC
		TdotL = dot(surface.aniso.T.xyz, L);
		BdotL = dot(surface.aniso.B, L);
		TdotH = dot(surface.aniso.T.xyz, H);
		BdotH = dot(surface.aniso.B, H);
#endif // ANISOTROPIC

		const half NdotL_raw = NdotL;
		const half wrap = saturate(surface.sss.a);
		const half3 sss_color = surface.sss.rgb;

		// View-dependent backlit translucency (Barre-Brisebois / Frostbite):
		const half3 H_back = normalize(L + surface.N * (half)0.35);
		const half VdotH_back = saturate(dot(surface.V, -H_back));

#ifdef CARTOON
		NdotH = smoothstep(0.98, 0.99, NdotH);

		// Soften the cel terminator smoothly with SSS amount (reduces to [0.005, 0.05] when wrap == 0):
		const half edge_low = (half)0.005 - wrap * (half)0.35;
		const half edge_high = lerp((half)0.05, (half)0.35, wrap);
		NdotL = smoothstep(edge_low, edge_high, NdotL_raw);

		// Smooth warm scatter glow centered along the softened terminator (0 when wrap == 0):
		const half NdotL_wrap = smoothstep((half)0.005 - wrap, edge_high, NdotL_raw);
		const half scatter_band = saturate(NdotL_wrap - NdotL);

		const half backlit = smoothstep(0.05, 0.5, pow4(VdotH_back)) * wrap * (half)0.5;
		NdotL_sss = saturate(NdotL + sss_color * (scatter_band + backlit));
#else
		NdotL = saturate(NdotL_raw);

		// Color-neutral scalar wrap terminator scatter (peaks around NdotL == 0, 0 on lit front side & when wrap == 0):
		const half NdotL_wrap = saturate((NdotL_raw + wrap) * rcp(sqr((half)1 + wrap)));
		const half scatter_band = saturate(NdotL_wrap - NdotL);

		// Forward scattering for backlit vegetation & thin skin, plus subtle backside fill:
		const half backlit = (pow4(VdotH_back) + saturate(-NdotL_raw) * (half)0.2) * wrap;
		NdotL_sss = NdotL + sss_color * (scatter_band + backlit);
#endif // CARTOON
	}
};


// These are the functions that will be used by shaders:

half3 BRDF_GetSpecular(in Surface surface, in SurfaceToLight surface_to_light)
{
#ifdef ANISOTROPIC
	half D = D_GGX_Anisotropic(surface.aniso.at, surface.aniso.ab, surface_to_light.TdotH, surface_to_light.BdotH, surface_to_light.NdotH);
	half Vis = V_SmithGGXCorrelated_Anisotropic(surface.aniso.at, surface.aniso.ab, surface.aniso.TdotV, surface.aniso.BdotV,
		surface_to_light.TdotL, surface_to_light.BdotL, surface.NdotV, surface_to_light.NdotL);
#else
	half roughnessBRDF = sqr(clamp(surface.roughness, min_roughness, 1));
	half D = D_GGX(roughnessBRDF, surface_to_light.NdotH, surface_to_light.H);
	half Vis = V_SmithGGXCorrelated(roughnessBRDF, surface.NdotV, surface_to_light.NdotL);
#endif // ANISOTROPIC

	half3 specular = D * Vis * surface_to_light.F * (1 + surface.f0 * surface.multiscatter);

#ifdef SHEEN
	specular *= surface.sheen.albedoScaling;
	half sheen_roughnessBRDF = sqr(clamp(surface.sheen.roughness, min_roughness, 1));
	D = D_Charlie(sheen_roughnessBRDF, surface_to_light.NdotH);
	Vis = V_Neubelt(surface.NdotV, surface_to_light.NdotL);
	specular += D * Vis * surface.sheen.color;
#endif // SHEEN

#ifdef CLEARCOAT
	specular *= 1 - surface.clearcoat.F;
	half NdotH = saturate(dot(surface.clearcoat.N, surface_to_light.H));
	half clearcoat_roughnessBRDF = sqr(clamp(surface.clearcoat.roughness, min_roughness, 1));
	D = D_GGX(clearcoat_roughnessBRDF, NdotH, surface_to_light.H);
	Vis = V_Kelemen(surface_to_light.LdotH);
	specular += D * Vis * surface.clearcoat.F;
#endif // CLEARCOAT

	return specular * surface_to_light.NdotL;
}
half3 BRDF_GetDiffuse(in Surface surface, in SurfaceToLight surface_to_light)
{
	half3 diffuse = max(0, surface_to_light.NdotL_sss - surface_to_light.F * surface_to_light.NdotL);

#ifdef SHEEN
	diffuse *= surface.sheen.albedoScaling;
#endif // SHEEN

#ifdef CLEARCOAT
	diffuse *= 1 - surface.clearcoat.F;
#endif // CLEARCOAT

	return diffuse;
}

#endif // WI_BRDF_HF

#ifndef WI_SURFACE_HF
#define WI_SURFACE_HF
#include "globals.hlsli"

// hard coded value for surfaces with simplified lighting:
//	occlusion = 1
//	roughness = 1
//	metalness = 0
//	reflectance = 0
static const half4 surfacemap_simple = half4(1, 1, 0, 0);
#define min_roughness 0.045

half3 F_Schlick(const half3 f0, half VoH)
{
	// Schlick 1994, "An Inexpensive BRDF Model for Physically-Based Rendering"
	half f90 = saturate(50.0 * dot(f0, 0.33)); // reflectance at grazing angle
	return f0 + (f90 - f0) * pow5(1.0 - VoH);
}

// https://www.unrealengine.com/en-US/blog/physically-based-shading-on-mobile
half3 EnvBRDFApprox(half3 SpecularColor, half Roughness, half NoV)
{
	const half4 c0 = { -1, -0.0275, -0.572, 0.022 };
	const half4 c1 = { 1, 0.0425, 1.04, -0.04 };
	half4 r = Roughness * c0 + c1;
	half a004 = min(r.x * r.x, exp2(-9.28 * NoV)) * r.x + r.y;
	half2 AB = half2(-1.04, 1.04) * a004 + r.zw;
	return SpecularColor * AB.x + AB.y;
}

struct SheenSurface
{
	half3 color;
	half roughness;

	// computed values:
	half DFG;
	half albedoScaling;
};

struct ClearcoatSurface
{
	half factor;
	half roughness;
	float3 N;

	// computed values:
	half3 R;
	half3 F;
};

struct AnisotropicSurface
{
	half2 direction;
	half strength;
	half3 T;

	// computed values:
	float at;
	float ab;
	half3 B;
	half TdotV;
	half BdotV;
};

struct SurfaceTextureSampler
{
	float4 uvsets;
#ifdef SURFACE_LOAD_QUAD_DERIVATIVES
	float4 uvsets_dx;
	float4 uvsets_dy;
#elif defined(SURFACE_LOAD_MIPCONE)
	float lod_constant0;
	float lod_constant1;
	float3 ray_direction;
	float3 surf_normal;
	float cone_width;
#endif // SURFACE_LOAD_QUAD_DERIVATIVES

	inline half4 Sample(in ShaderTextureSlot tex, in SamplerState sam, in float4 custom_uvsets)
	{
#ifdef SURFACE_LOAD_QUAD_DERIVATIVES
		return tex.SampleGrad(sam, custom_uvsets, uvsets_dx, uvsets_dy);
#elif defined(SURFACE_LOAD_MIPCONE)
		float lod = compute_texture_lod(tex.GetTexture(), tex.GetUVSet() == 0 ? lod_constant0 : lod_constant1, ray_direction, surf_normal, cone_width);
		return tex.SampleLevel(sam, custom_uvsets, lod);
#else
		return tex.SampleLevel(sam, custom_uvsets, 0);
#endif // SURFACE_LOAD_QUAD_DERIVATIVES
	}
	inline half4 Sample(in ShaderTextureSlot tex, in SamplerState sam)
	{
		return Sample(tex, sam, uvsets);
	}
};

struct Surface
{
	// Fill these yourself:
	float3 P;				// world space position
	float3 N;				// world space normal
	float3 V;				// world space view vector

	half4 baseColor;
	half3 albedo;			// diffuse light absorbtion value (rgb)
	half3 f0;				// fresnel value (rgb) (reflectance at incidence angle, also known as specular color)
	half roughness;			// roughness: [0:smooth -> 1:rough] (perceptual)
	half occlusion;			// occlusion [0 -> 1]
	half opacity;			// opacity for blending operation [0 -> 1]
	half3 emissiveColor;	// light emission [0 -> 1]
	float4 refraction;		// refraction color (rgb), refraction amount (a)
	half transmission;		// transmission factor
	min16uint2 pixel;		// pixel coordinate (used for randomization effects)
	float2 screenUV;		// pixel coordinate in UV space [0 -> 1] (used for randomization effects)
	half4 T;				// tangent
	half3 B;				// bitangent
	half4 sss;				// subsurface scattering color * amount
	half4 sss_inv;			// 1 / (1 + sss)
	uint layerMask;			// the engine-side layer mask
	half3 facenormal;		// surface normal without normal map
	uint uid_validate;
	float hit_depth;
	half3 gi;
	half3 bumpColor;
	half3 ssgi;
	half3 extinction;
	half3 dominant_lightdir;
	half3 dominant_lightcolor;

	// It's good to use bools instead of flags in shaders, because bools of all lanes can be combined into one SGPR
	bool receiveshadow;
	bool is_backface;
	bool gi_applied;
	bool capsuleshadow_disabled;

	// These will be computed when calling Update():
	half NdotV;				// cos(angle between normal and view vector)
	half3 R;				// reflection vector
	half3 F;				// fresnel term computed from NdotV, includes multi-scatter compensation
	half multiscatter;		// 1/E - 1, specular energy lost to single scattering (E = directional albedo for f0 = 1)

#ifdef SURFACE_LOAD_MIPCONE
	RayCone raycone;
#endif // SURFACE_LOAD_MIPCONE

#ifdef SHEEN
	SheenSurface sheen;
#endif // SHEEN

#ifdef CLEARCOAT
	ClearcoatSurface clearcoat;
#endif // CLEARCOAT

#ifdef ANISOTROPIC
	AnisotropicSurface aniso;
#endif // ANISOTROPIC

	inline void init()
	{
		P = 0;
		V = 0;
		N = 0;
		baseColor = 1;
		albedo = 1;
		f0 = 0;
		roughness = 1;
		occlusion = 1;
		opacity = 1;
		emissiveColor = 0;
		refraction = 0;
		transmission = 0;
		pixel = 0;
		screenUV = 0;
		T = 0;
		B = 0;
		sss = 0;
		sss_inv = 1;
		layerMask = ~0;
		facenormal = 0;
		gi = 0;
		bumpColor = 0;
		ssgi = 0;
		extinction = 0;
		dominant_lightdir = GetSunDirection() * half3(-1, 1, -1);
		dominant_lightcolor = 0;
		
		receiveshadow = true;
		is_backface = false;
		gi_applied = false;
		capsuleshadow_disabled = true;

		uid_validate = 0;
		hit_depth = 0;

#ifdef SURFACE_LOAD_MIPCONE
		raycone = (RayCone)0;
#endif // SURFACE_LOAD_MIPCONE

#ifdef SHEEN
		sheen.color = 0;
		sheen.roughness = 0;
#endif // SHEEN

#ifdef CLEARCOAT
		clearcoat.factor = 0;
		clearcoat.roughness = 0;
		clearcoat.N = 0;
#endif // CLEARCOAT

#ifdef ANISOTROPIC
		aniso.strength = 0;
		aniso.direction = float2(1, 0);
		aniso.T = 0;
#endif // ANISOTROPIC
	}

	inline void create(in ShaderMaterial material)
	{
		sss = material.GetSSS();
		sss_inv = material.GetSSSInverse();
		SetReceiveShadow(material.IsReceiveShadow());
		SetCapsuleShadowDisabled(material.IsCapsuleShadowDisabled());
	}

	inline void create(
		in ShaderMaterial material,
		in half4 _baseColor,
		in half4 surfaceMap,
		in half4 specularMap = 1
	)
	{
		baseColor = _baseColor;
		if (material.IsTransparent() || material.GetAlphaTest() > 0)
		{
			opacity = baseColor.a;
		}
		else
		{
			opacity = 1;
		}
		f0 = material.GetSpecular() * specularMap.rgb * specularMap.a;

		if (GetFrame().options & OPTION_BIT_FORCE_DIFFUSE_LIGHTING)
		{
			f0 = surfaceMap.b = surfaceMap.a = 0;
		}

		if (GetFrame().options & OPTION_BIT_FORCE_UNLIT)
		{
			albedo = baseColor.rgb;
		}

		[branch]
		if (material.IsUsingSpecularGlossinessWorkflow())
		{
			// Specular-glossiness workflow:
			roughness = material.GetRoughness() * saturate(1 - surfaceMap.a);
			f0 *= surfaceMap.rgb;
			albedo = baseColor.rgb;
		}
		else
		{
			// Metallic-roughness workflow:
			if (material.IsOcclusionEnabled_Primary())
			{
				occlusion *= surfaceMap.r;
			}
			roughness = surfaceMap.g;
			const half metalness = surfaceMap.b;
			const half reflectance = surfaceMap.a;
			albedo = baseColor.rgb * (1 - metalness); // dielectric Fresnel loss is applied as (1 - F) in the diffuse terms, not here
			f0 *= lerp(reflectance.xxx, baseColor.rgb, metalness);
		}

#ifdef UNLIT
		albedo = baseColor.rgb;
#endif // UNLIT

		create(material);
	}
	
	inline void update()
	{
		// the basic roughness must be between [0,1], do not clamp it here for BRDF,
		//	because it is also used for other effects (eg. envmaps, reflections, etc.)
		//	BRDF roughness (squared) will have the clamping just before it is computed
		roughness = saturate(roughness);

#ifdef SHEEN
		sheen.roughness = saturate(sheen.roughness);
#endif // SHEEN

#ifdef CLEARCOAT
		clearcoat.roughness = saturate(clearcoat.roughness);
#endif // CLEARCOAT

		NdotV = saturate(dot(N, V) + 1e-5);
		
#ifdef CARTOON
		F = F_Schlick(f0, NdotV);
		multiscatter = 0;
#else
		F = EnvBRDFApprox(f0, roughness, NdotV);
		// Multi-scatter energy compensation: Fdez-Aguero 2019, Turquin 2019
		multiscatter = 1.0 / EnvBRDFApprox(1, roughness, NdotV).x - 1;
		F *= 1 + f0 * multiscatter;
#endif // CARTOON

		R = -reflect(V, N);

#ifdef SHEEN
		// Sheen energy compensation: https://dassaultsystemes-technology.github.io/EnterprisePBRShadingModel/spec-2021x.md.html#figure_energy-compensation-sheen-e
		sheen.DFG = texture_sheenlut.SampleLevel(sampler_linear_clamp, half2(NdotV, sheen.roughness), 0).r;
		sheen.albedoScaling = 1.0 - max3(sheen.color) * sheen.DFG;
#endif // SHEEN

#ifdef CLEARCOAT
		float clearcoatNdotV = saturate(dot(clearcoat.N, V) + 1e-5);
		const half3 clearcoat_f0 = 0.04; // the coat is its own dielectric layer (IOR 1.5, as in Filament), independent of the base
#ifdef CARTOON
		clearcoat.F = F_Schlick(clearcoat_f0, clearcoatNdotV);
#else
		clearcoat.F = EnvBRDFApprox(clearcoat_f0, clearcoat.roughness, clearcoatNdotV);
#endif // CARTOON
		clearcoat.F *= clearcoat.factor;
		clearcoat.R = -reflect(V, clearcoat.N);
#endif // CLEARCOAT

		B = cross(T.xyz, N) * T.w; // Compute bitangent again after normal mapping

#ifdef ANISOTROPIC
		aniso.B = cross(N, aniso.T);
		aniso.TdotV = dot(aniso.T.xyz, V);
		aniso.BdotV = dot(aniso.B, V);
		half roughnessBRDF = sqr(clamp(roughness, min_roughness, 1));
		aniso.at = max(0, roughnessBRDF * (1 + aniso.strength));
		aniso.ab = max(0, roughnessBRDF * (1 - aniso.strength));
#endif // ANISOTROPIC

#ifdef CARTOON
		F = smoothstep(0.1, 0.5, F);
#endif // CARTOON
		
		if ((GetFrame().options & OPTION_BIT_FORCE_DIFFUSE_LIGHTING) || (GetFrame().options & OPTION_BIT_FORCE_UNLIT))
		{
			F = 0;
		}
	}

	inline bool IsReceiveShadow() { return receiveshadow; }
	inline bool IsBackface() { return is_backface; }
	inline bool IsGIApplied() { return gi_applied; }
	inline bool IsCapsuleShadowDisabled() { return capsuleshadow_disabled; }
	
	inline void SetReceiveShadow(bool value) { receiveshadow = value; }
	inline void SetBackface(bool value) { is_backface = value; }
	inline void SetGIApplied(bool value) { gi_applied = value; }
	inline void SetCapsuleShadowDisabled(bool value) { capsuleshadow_disabled = value; }


	ShaderMeshInstance inst;
	ShaderGeometry geometry;
	ShaderMaterial material;
	uint materialIndex;
	float2 bary;
#ifdef SURFACE_LOAD_QUAD_DERIVATIVES
	float2 bary_dx;
	float2 bary_dy;
	float3 P_dx;
	float3 P_dy;
#endif // SURFACE_LOAD_QUAD_DERIVATIVES
	uint i0;
	uint i1;
	uint i2;
	float4 data0;
	float4 data1;
	float4 data2;
	float3 pre;

	inline void apply_tiled_decals(inout half4 surfaceMap, in SamplerState sam, in uint flatTileIndex, in ShaderCamera camera)
	{
#ifndef DISABLE_DECALS
		[branch]
		if (decals().empty())
			return;
		if (camera.buffer_entitytiles_index < 0)
			return;

		// decals are enabled, loop through them first:
		half4 decalAccumulation = 0;
		half4 decalBumpAccumulation = 0;
		half4 decalSurfaceAccumulation = 0;
		half decalSurfaceAccumulationAlpha = 0;

#ifdef SURFACE_LOAD_QUAD_DERIVATIVES
		const float3 dP_dx = P_dx;
		const float3 dP_dy = P_dy;
#else
		const float3 dP_dx = ddx_coarse(P);
		const float3 dP_dy = ddy_coarse(P);
#endif // SURFACE_LOAD_QUAD_DERIVATIVES

		// Loop through decal buckets in the tile:
		ShaderEntityIterator iterator = decals();
		for (uint bucket = iterator.first_bucket(); bucket <= iterator.last_bucket(); ++bucket)
		{
			uint bucket_bits = load_entitytile(camera, flatTileIndex + bucket);
			bucket_bits = iterator.mask_entity(bucket, bucket_bits);

#ifndef SURFACE_LOAD_QUAD_DERIVATIVES
			// This is the wave scalarizer from Improved Culling - Siggraph 2017 [Drobot]:
			bucket_bits = WaveReadLaneFirst(WaveActiveBitOr(bucket_bits));
#endif // SURFACE_LOAD_QUAD_DERIVATIVES

			[loop]
			while (WaveActiveAnyTrue(bucket_bits != 0 && decalAccumulation.a < 1 && decalBumpAccumulation.a < 1 && decalSurfaceAccumulationAlpha < 1))
			{
				// Retrieve global entity index from local bucket, then remove bit from local bucket:
				const uint bucket_bit_index = firstbitlow(bucket_bits);
				bucket_bits ^= 1u << bucket_bit_index;

				const uint entity_index = bucket * 32 + bucket_bit_index;
				ShaderEntity decal = load_entity(entity_index);

				float4x4 decalProjection = load_entitymatrix(entity_index); // note: straight entity-matrix mapping ok
				const int decalTexture = asint(decalProjection[3][0]);
				const int decalNormal = asint(decalProjection[3][1]);
				const int decalSurfacemap = asint(decalProjection[3][2]);
				const int decalDisplacementmap = asint(decalProjection[3][3]);

				// under here will be VGPR!
				if ((decal.layerMask & layerMask) == 0)
					continue;
				const float3 clipSpacePos = mul((float3x4)decalProjection, float4(P, 1)).xyz;
				float3 uvw = box_to_uv(clipSpacePos.xyz);
				[branch]
				if (is_saturated(uvw))
				{
					uvw.xy = mad(uvw.xy, decal.shadowAtlasMulAdd.xy, decal.shadowAtlasMulAdd.zw);
					// mipmapping needs to be performed by hand:
					const float2 decalDX = mul(dP_dx, (float3x3)decalProjection).xy;
					const float2 decalDY = mul(dP_dy, (float3x3)decalProjection).xy;
					half4 decalColor = decal.GetColor();
					// blend out if close to cube Z:
					const half edgeBlend = 1 - pow8(saturate(abs((half)clipSpacePos.z)));
					const half slopeBlend = decal.GetConeAngleCos() > 0 ? pow(saturate(dot((half3)N, decal.GetDirection())), decal.GetConeAngleCos()) : 1;
					decalColor.a *= edgeBlend * slopeBlend;
					[branch]
					if (decalDisplacementmap >= 0)
					{
						const half3 t = (half3)get_right(decalProjection);
						const half3 b = -(half3)get_up(decalProjection);
						const half3 n = (half3)N;
						const half3x3 tbn = half3x3(t, b, n);
						float4 inoutuv = uvw.xyxy;
						ParallaxOcclusionMapping_Impl(
							inoutuv,
							V,
							tbn,
							decal.GetLength(),
							bindless_textures_half4[descriptor_index(decalDisplacementmap)],
							uvw.xy,
							decalDX,
							decalDY,
							sampler_linear_clamp
						);
						uvw.xy = inoutuv.xy;
					}
					[branch]
					if (decalTexture >= 0)
					{
						decalColor *= bindless_textures_half4[descriptor_index(decalTexture)].SampleGrad(sam, uvw.xy, decalDX, decalDY);
						if ((decal.GetFlags() & ENTITY_FLAG_DECAL_BASECOLOR_ONLY_ALPHA) == 0)
						{
							// perform manual blending of decals:
							//  NOTE: they are sorted top-to-bottom, but blending is performed bottom-to-top
							decalAccumulation.rgb = mad(1 - decalAccumulation.a, decalColor.a * decalColor.rgb, decalAccumulation.rgb);
							decalAccumulation.a = mad(1 - decalColor.a, decalAccumulation.a, decalColor.a);
						}
					}
					[branch]
					if (decalNormal >= 0)
					{
						half3 decalBumpColor = half3(bindless_textures_half4[descriptor_index(decalNormal)].SampleGrad(sam, uvw.xy, decalDX, decalDY).rg, 1);
						decalBumpColor = decalBumpColor * 2 - 1;
						decalBumpColor.rg *= decal.GetAngleScale();
						decalBumpAccumulation.rgb = mad(1 - decalBumpAccumulation.a, decalColor.a * decalBumpColor.rgb, decalBumpAccumulation.rgb);
						decalBumpAccumulation.a = mad(1 - decalColor.a, decalBumpAccumulation.a, decalColor.a);
					}
					[branch]
					if (decalSurfacemap >= 0)
					{
						half4 decalSurfaceColor = (half4)bindless_textures_half4[descriptor_index(decalSurfacemap)].SampleGrad(sam, uvw.xy, decalDX, decalDY);
						decalSurfaceAccumulation = mad(1 - decalSurfaceAccumulationAlpha, decalColor.a * decalSurfaceColor, decalSurfaceAccumulation);
						decalSurfaceAccumulationAlpha = mad(1 - decalColor.a, decalSurfaceAccumulationAlpha, decalColor.a);
					}
				}

			}
		}

		baseColor.rgb = mad(baseColor.rgb, 1 - decalAccumulation.a, decalAccumulation.rgb);
		bumpColor.rgb = mad(bumpColor.rgb, 1 - decalBumpAccumulation.a, decalBumpAccumulation.rgb);
		surfaceMap = mad(surfaceMap, 1 - decalSurfaceAccumulationAlpha, decalSurfaceAccumulation);
#endif // DISABLE_DECALS
	}

	bool preload_internal(PrimitiveID prim)
	{
		if (prim.instanceIndex >= GetScene().instanceCount)
			return false;
		inst = load_instance(prim.instanceIndex);
		if (uid_validate != 0 && inst.uid != uid_validate)
			return false;

		uint geometryIndex = inst.geometryOffset + prim.subsetIndex;
		if (geometryIndex >= GetScene().geometryCount)
			return false;
		geometry = load_geometry(geometryIndex);
		if (geometry.vb_pos_wind < 0)
			return false;

#ifdef PRIMITIVEID_FROM_MESHLET_OPTIMIZED
		// Here the materialIndex is loaded with less indirection, directly available from unpacked meshlet data in primitiveID
		materialIndex = prim.materialIndex;
#else
		materialIndex = geometry.materialIndex;
#endif // PRIMITIVEID_FROM_MESHLET_OPTIMIZED

		if (materialIndex >= GetScene().materialCount)
			return false;
		material = load_material(materialIndex);
		create(material);

		layerMask = material.layerMask & inst.layerMask;

		const uint3 tri = prim.tri();
		i0 = tri[0];
		i1 = tri[1];
		i2 = tri[2];

		Buffer<float4> buf = bindless_buffers_float4[MakeUniformResourceIndex(geometry.vb_pos_wind)];
		data0 = buf[i0];
		data1 = buf[i1];
		data2 = buf[i2];

		return true;
	}
	void load_internal(uint flatTileIndex = 0)
	{
		SamplerState sam = bindless_samplers[MakeUniformResourceIndex(material.sampler_descriptor)];

		const bool is_hairparticle = geometry.flags & SHADERMESH_FLAG_HAIRPARTICLE;
		const bool is_emittedparticle = geometry.flags & SHADERMESH_FLAG_EMITTEDPARTICLE;
		const bool simple_lighting = is_hairparticle || is_emittedparticle;

		half3 Nunnormalized = 0;
		
		[branch]
		if (geometry.vb_nor >= 0)
		{
			Buffer<float4> buf = bindless_buffers_float4[MakeUniformResourceIndex(geometry.vb_nor)];
			float3 n0 = mul(inst.transformRaw.GetMatrixAdjoint(), buf[i0].xyz);
			float3 n1 = mul(inst.transformRaw.GetMatrixAdjoint(), buf[i1].xyz);
			float3 n2 = mul(inst.transformRaw.GetMatrixAdjoint(), buf[i2].xyz);
			n0 = any(n0) ? normalize(n0) : 0;
			n1 = any(n1) ? normalize(n1) : 0;
			n2 = any(n2) ? normalize(n2) : 0;
			N = attribute_at_bary(n0, n1, n2, bary);
		}
		
		if (is_backface && !is_hairparticle && !is_emittedparticle)
		{
			N = -N;
		}
		Nunnormalized = N; // after normalized-interpolated at barycentric, this is unnormalized!
		N = normalize(N);
		facenormal = N;

		SurfaceTextureSampler texSampler = (SurfaceTextureSampler)0;

#ifdef SURFACE_LOAD_MIPCONE
		float3 p0 = data0.xyz;
		float3 p1 = data1.xyz;
		float3 p2 = data2.xyz;
		float3 P0 = mul(inst.transform.GetMatrix(), float4(p0, 1)).xyz;
		float3 P1 = mul(inst.transform.GetMatrix(), float4(p1, 1)).xyz;
		float3 P2 = mul(inst.transform.GetMatrix(), float4(p2, 1)).xyz;
		const float triangle_constant = rcp(twice_triangle_area(P0, P1, P2));
		texSampler.ray_direction = V;
		texSampler.cone_width = raycone.width_at_t(hit_depth);
		//texSampler.surf_normal = facenormal;
		texSampler.surf_normal = normalize(cross(P2 - P1, P1 - P0)); // compute the facenormal, because particles could have fake facenormal which doesn't work well with mipcones!
#endif // SURFACE_LOAD_MIPCONE

		[branch]
		if (geometry.vb_uvs >= 0)
		{
			Buffer<float4> buf = bindless_buffers_float4[MakeUniformResourceIndex(geometry.vb_uvs)];
			const float4 raw0 = buf[i0];
			const float4 e1 = buf[i1] - raw0;
			const float4 e2 = buf[i2] - raw0;

			// Affine UV range & texMulAdd transforms commute with barycentric interpolation:
			texSampler.uvsets = mad(e1, bary.x, mad(e2, bary.y, raw0));
			texSampler.uvsets = lerp(geometry.uv_range_min.xyxy, geometry.uv_range_max.xyxy, texSampler.uvsets);
			texSampler.uvsets.xy = mad(texSampler.uvsets.xy, material.texMulAdd.xy, material.texMulAdd.zw);

#if defined(SURFACE_LOAD_MIPCONE) || defined(SURFACE_LOAD_QUAD_DERIVATIVES)
			float4 uv_deriv_scale = (geometry.uv_range_max - geometry.uv_range_min).xyxy;
			uv_deriv_scale.xy *= material.texMulAdd.xy;
#endif // SURFACE_LOAD_MIPCONE || SURFACE_LOAD_QUAD_DERIVATIVES

#ifdef SURFACE_LOAD_MIPCONE
			const float uv_area0 = abs(e1.x * e2.y - e2.x * e1.y) * abs(uv_deriv_scale.x * uv_deriv_scale.y);
			const float uv_area1 = abs(e1.z * e2.w - e2.z * e1.w) * abs(uv_deriv_scale.z * uv_deriv_scale.w);
			texSampler.lod_constant0 = 0.5 * log2(uv_area0 * triangle_constant);
			texSampler.lod_constant1 = 0.5 * log2(uv_area1 * triangle_constant);

			const float lod_uvset0 = compute_texture_lod(65536, 65536, texSampler.lod_constant0, texSampler.ray_direction, texSampler.surf_normal, texSampler.cone_width);
			const float lod_uvset1 = compute_texture_lod(65536, 65536, texSampler.lod_constant1, texSampler.ray_direction, texSampler.surf_normal, texSampler.cone_width);
			const uint resolution0 = 65536u >> clamp(uint(lod_uvset0), 1u, 16u);
			const uint resolution1 = 65536u >> clamp(uint(lod_uvset1), 1u, 16u);
			write_mipmap_feedback(materialIndex, resolution0, resolution1);
#endif // SURFACE_LOAD_MIPCONE

#ifdef SURFACE_LOAD_QUAD_DERIVATIVES
			texSampler.uvsets_dx = (e1 * bary_dx.x + e2 * bary_dx.y) * uv_deriv_scale;
			texSampler.uvsets_dy = (e1 * bary_dy.x + e2 * bary_dy.y) * uv_deriv_scale;
#ifdef TEXTURE_STREAMING_FEEDBACK
			write_mipmap_feedback(materialIndex, texSampler.uvsets_dx, texSampler.uvsets_dy);
			material.textures[BASECOLORMAP].WriteVirtualFeedback(texSampler.uvsets, texSampler.uvsets_dx, texSampler.uvsets_dy);
#endif // TEXTURE_STREAMING_FEEDBACK
#endif // SURFACE_LOAD_QUAD_DERIVATIVES
		}

		half3x3 TBN = half3x3(1,0,0, 0,1,0, 0,0,1);

		[branch]
		if (geometry.vb_tan >= 0)
		{
			Buffer<float4> buf = bindless_buffers_float4[MakeUniformResourceIndex(geometry.vb_tan)];
			float4 t0 = buf[i0];
			float4 t1 = buf[i1];
			float4 t2 = buf[i2];
			t0.xyz = mul(inst.transformRaw.GetMatrixAdjoint(), t0.xyz);
			t1.xyz = mul(inst.transformRaw.GetMatrixAdjoint(), t1.xyz);
			t2.xyz = mul(inst.transformRaw.GetMatrixAdjoint(), t2.xyz);
			t0.xyz = any(t0.xyz) ? normalize(t0.xyz) : 0;
			t1.xyz = any(t1.xyz) ? normalize(t1.xyz) : 0;
			t2.xyz = any(t2.xyz) ? normalize(t2.xyz) : 0;
			T = attribute_at_bary(t0, t1, t2, bary);
			T.w = T.w < 0 ? -1 : 1;
			half3 bitangent = cross(T.xyz, Nunnormalized) * T.w;
			TBN = half3x3(T.xyz, bitangent, Nunnormalized); // unnormalized TBN! http://www.mikktspace.com/
			
			T.xyz = normalize(T.xyz);

#ifdef PARALLAXOCCLUSIONMAPPING
			[branch]
			if (material.textures[DISPLACEMENTMAP].IsValid())
			{
				const float2 uv = material.textures[DISPLACEMENTMAP].GetUVSet() == 0 ? texSampler.uvsets.xy : texSampler.uvsets.zw;
#ifdef SURFACE_LOAD_QUAD_DERIVATIVES
				const float2 uv_dx = material.textures[DISPLACEMENTMAP].GetUVSet() == 0 ? texSampler.uvsets_dx.xy : texSampler.uvsets_dx.zw;
				const float2 uv_dy = material.textures[DISPLACEMENTMAP].GetUVSet() == 0 ? texSampler.uvsets_dy.xy : texSampler.uvsets_dy.zw;
#else
				const float2 uv_dx = 0;
				const float2 uv_dy = 0;
#endif // SURFACE_LOAD_QUAD_DERIVATIVES
				Texture2D<half4> tex = bindless_textures_half4[MakeUniformResourceIndex(material.textures[DISPLACEMENTMAP].texture_descriptor)];
				ParallaxOcclusionMapping_Impl(
					texSampler.uvsets,
					V,
					TBN,
					material.GetParallaxOcclusionMapping(),
					tex,
					uv,
					uv_dx,
					uv_dy
				);
			}
#endif // PARALLAXOCCLUSIONMAPPING

			// Normal mapping:
			[branch]
			if (material.textures[NORMALMAP].IsValid())
			{
#ifdef WATER
				[branch]
				if (material.GetShaderType() == SHADERTYPE_WATER)
				{
					// WATER NORMALMAP
					half2 bumpColor0 = texSampler.Sample(material.textures[NORMALMAP], sam, texSampler.uvsets - material.texMulAdd.wwww).rg * 2 - 1;
					half2 bumpColor1 = texSampler.Sample(material.textures[NORMALMAP], sam, texSampler.uvsets + material.texMulAdd.zwzw).rg * 2 - 1;
					bumpColor = half3(bumpColor0 + bumpColor1, 1) * material.GetRefraction();
					N = normalize(lerp(N, mul(normalize(bumpColor), TBN), material.GetNormalMapStrength()));
					bumpColor.rg *= material.GetNormalMapStrength();
				}
				else {
#endif // WATER

				bumpColor = half3(texSampler.Sample(material.textures[NORMALMAP], sam).rg, 1);
				bumpColor = bumpColor * 2 - 1;
				bumpColor.rg *= material.GetNormalMapStrength();
				
#ifdef WATER
				} // water else
#endif // WATER
			}

#ifdef ANISOTROPIC
			aniso.strength = material.GetAnisotropy();
			aniso.direction = half2(material.GetAnisotropyCos(), material.GetAnisotropySin());

			[branch]
			if (material.textures[ANISOTROPYMAP].IsValid())
			{
				half2 anisotropyTexture = texSampler.Sample(material.textures[ANISOTROPYMAP], sam).rg * 2 - 1;

				aniso.strength *= length(anisotropyTexture);
				aniso.direction = mul(half2x2(aniso.direction.x, aniso.direction.y, -aniso.direction.y, aniso.direction.x), normalize(anisotropyTexture));
			}

			aniso.T = normalize(mul(TBN, half3(aniso.direction, 0)));

#endif // ANISOTROPIC

		}

		baseColor = is_emittedparticle ? 1 : material.GetBaseColor();
		baseColor *= inst.GetColor();

#ifndef INTERIORMAPPING
		[branch]
		if (material.textures[BASECOLORMAP].IsValid())
		{
			half4 baseColorMap = texSampler.Sample(material.textures[BASECOLORMAP], sam);
			if ((GetFrame().options & OPTION_BIT_DISABLE_ALBEDO_MAPS) == 0)
			{
				baseColor *= baseColorMap;
			}
			else
			{
				baseColor.a *= baseColorMap.a;
			}
		}
#endif // INTERIORMAPPING
		
		[branch]
		if (material.textures[TRANSPARENCYMAP].IsValid())
		{
			baseColor.a *= texSampler.Sample(material.textures[TRANSPARENCYMAP], sam).r;
		}

		[branch]
		if (geometry.vb_col >= 0 && material.IsUsingVertexColors())
		{
			Buffer<half4> buf = bindless_buffers_half4[MakeUniformResourceIndex(geometry.vb_col)];
			const half4 c0 = buf[i0];
			const half4 c1 = buf[i1];
			const half4 c2 = buf[i2];
			half4 vertexColor = attribute_at_bary(c0, c1, c2, bary);
			baseColor *= vertexColor;
		}

		[branch]
		if (inst.vb_ao >= 0 && material.IsUsingVertexAO())
		{
			Buffer<half> buf = bindless_buffers_half[MakeUniformResourceIndex(inst.vb_ao)];
			const half ao0 = buf[i0];
			const half ao1 = buf[i1];
			const half ao2 = buf[i2];
			half ao = attribute_at_bary(ao0, ao1, ao2, bary);
			occlusion = ao;
		}

		[branch]
		if (inst.lightmap >= 0 && geometry.vb_atl >= 0)
		{
			Buffer<float2> buf = bindless_buffers_float2[MakeUniformResourceIndex(geometry.vb_atl)];
			const float2 a0 = buf[i0];
			const float2 a1 = buf[i1];
			const float2 a2 = buf[i2];
			float2 atlas = attribute_at_bary(a0, a1, a2, bary);

			Texture2D<half4> tex = bindless_textures_half4[MakeUniformResourceIndex(inst.lightmap)];
			gi = tex.SampleLevel(sampler_linear_clamp, atlas, 0).rgb;
			SetGIApplied(true);
		}

		half4 surfaceMap = 1;
		[branch]
		if (material.textures[SURFACEMAP].IsValid() && !simple_lighting)
		{
			surfaceMap = texSampler.Sample(material.textures[SURFACEMAP], sam);
		}

		[branch]
		if (!material.IsUsingSpecularGlossinessWorkflow())
		{
			// Premultiply these before evaluating decals:
			surfaceMap.g *= material.GetRoughness();
			surfaceMap.b *= material.GetMetalness();
			surfaceMap.a *= material.GetReflectance();
		}

		if (simple_lighting)
		{
			surfaceMap = surfacemap_simple;
		}

		emissiveColor = material.GetEmissive() * inst.GetEmissive();
		if (is_emittedparticle)
		{
			emissiveColor *= baseColor.rgb * baseColor.a;
		}
		else
		{
			[branch]
			if (material.textures[EMISSIVEMAP].IsValid())
			{
				half4 emissiveMap = texSampler.Sample(material.textures[EMISSIVEMAP], sam);
				emissiveColor *= emissiveMap.rgb * emissiveMap.a;
			}
		}

		if (material.IsAdditive())
		{
			emissiveColor += baseColor.rgb * baseColor.a;
		}

#ifdef SURFACE_LOAD_QUAD_DERIVATIVES
#ifdef TERRAINBLENDED
		[branch]
		if (material.GetTerrainBlendRcp() > 0)
		{
			// Blend object into terrain material:
			ShaderTerrain terrain = GetScene().terrain;
			[branch]
			if(terrain.chunk_buffer >= 0)
			{
				int2 chunk_coord = floor((P.xz - terrain.center_chunk_pos.xz) / terrain.chunk_size);
				if(chunk_coord.x >= -terrain.chunk_buffer_range && chunk_coord.x <= terrain.chunk_buffer_range && chunk_coord.y >= -terrain.chunk_buffer_range && chunk_coord.y <= terrain.chunk_buffer_range)
				{
					uint chunk_idx = flatten2D(chunk_coord + terrain.chunk_buffer_range, terrain.chunk_buffer_range * 2 + 1);
					ShaderTerrainChunk chunk = bindless_structured_terrain_chunks[MakeUniformResourceIndex(terrain.chunk_buffer)][chunk_idx];
				
					[branch]
					if(chunk.heightmap >= 0)
					{
						Texture2D terrain_heightmap = bindless_textures[NonUniformResourceIndex(chunk.heightmap)];
						float2 chunk_min = terrain.center_chunk_pos.xz + chunk_coord * terrain.chunk_size;
						float2 chunk_max = terrain.center_chunk_pos.xz + terrain.chunk_size + chunk_coord * terrain.chunk_size;
						float2 terrain_uv = saturate(inverse_lerp(chunk_min, chunk_max, P.xz));
						float terrain_height0 = terrain_heightmap.SampleLevel(sampler_linear_clamp, terrain_uv, 0).r;
						float terrain_height1 = terrain_heightmap.SampleLevel(sampler_linear_clamp, terrain_uv, 0, int2(1, 0)).r;
						float terrain_height2 = terrain_heightmap.SampleLevel(sampler_linear_clamp, terrain_uv, 0, int2(0, 1)).r;
						float3 P0 = float3(0, terrain_height0, 0); 
						float3 P1 = float3(1, terrain_height1, 0); 
						float3 P2 = float3(0, terrain_height2, 1);
						float3 terrain_normal = normalize(cross(P2 - P0, P1 - P0));
						float terrain_height = lerp(terrain.min_height, terrain.max_height, terrain_height0);
						float object_height = P.y;
						float diff = (object_height - terrain_height) * material.GetTerrainBlendRcp();
						float blend = 1 - sqr(saturate(diff));
						//blend *= lerp(1, saturate((noise_gradient_3D(P * 2) * 0.5 + 0.5) * 2), saturate(diff));
						//terrain_uv = lerp(saturate(inverse_lerp(chunk_min, chunk_max, P.xz - N.xz * diff)), terrain_uv, saturate(N.y)); // uv stretching improvement: stretch in normal direction if normal gets horizontal
						ShaderMaterial terrain_material = load_material(chunk.materialID);
						terrain_uv = mad(terrain_uv, terrain_material.texMulAdd.xy, terrain_material.texMulAdd.zw);
						float2 terrain_uv_dx = terrain_uv - saturate(inverse_lerp(chunk_min, chunk_max, (P - P_dx).xz));
						float2 terrain_uv_dy = terrain_uv - saturate(inverse_lerp(chunk_min, chunk_max, (P - P_dy).xz));
						float4 terrain_baseColor = terrain_material.textures[BASECOLORMAP].SampleGrad(sam, terrain_uv.xyxy, terrain_uv_dx.xyxy, terrain_uv_dy.xyxy);
						float4 terrain_bumpColor = terrain_material.textures[NORMALMAP].SampleGrad(sam, terrain_uv.xyxy, terrain_uv_dx.xyxy, terrain_uv_dy.xyxy);
						float4 terrain_surfaceMap = terrain_material.textures[SURFACEMAP].SampleGrad(sam, terrain_uv.xyxy, terrain_uv_dx.xyxy, terrain_uv_dy.xyxy);
						float3 terrain_emissiveMap = terrain_material.textures[EMISSIVEMAP].SampleGrad(sam, terrain_uv.xyxy, terrain_uv_dx.xyxy, terrain_uv_dy.xyxy).rgb;
						baseColor = lerp(baseColor, terrain_baseColor, blend);
						bumpColor = lerp(bumpColor, terrain_bumpColor.rgb * 2 - 1, blend);
						surfaceMap = lerp(surfaceMap, terrain_surfaceMap, blend);
						emissiveColor += terrain_emissiveMap * terrain_material.GetEmissive() * blend;
						Nunnormalized = lerp(Nunnormalized, terrain_normal, blend);
						TBN[2] = Nunnormalized;
						N = normalize(Nunnormalized);
					}
				}
			}
		}
#endif // TERRAINBLENDED
#endif // SURFACE_LOAD_QUAD_DERIVATIVES

#ifdef SURFACE_LOAD_QUAD_DERIVATIVES
		if (!simple_lighting)
		{
			apply_tiled_decals(surfaceMap, sam, flatTileIndex, GetCamera());
		}
#endif // SURFACE_LOAD_QUAD_DERIVATIVES

		if (any(bumpColor))
		{
			N = normalize(mul(bumpColor, TBN));
		}

		half4 specularMap = 1;
		[branch]
		if (material.textures[SPECULARMAP].IsValid() && !simple_lighting)
		{
			specularMap = texSampler.Sample(material.textures[SPECULARMAP], sam);
		}

		create(material, baseColor, surfaceMap, specularMap);

		[branch]
		if (inst.vb_wetmap >= 0)
		{
			Buffer<half> buf = bindless_buffers_half[MakeUniformResourceIndex(inst.vb_wetmap)];
			const half wet0 = buf[i0];
			const half wet1 = buf[i1];
			const half wet2 = buf[i2];
			const half wet = attribute_at_bary(wet0, wet1, wet2, bary);
			if(wet > 0)
			{
				albedo = lerp(albedo, 0, wet);
				if(!is_hairparticle) // hair particle roughness modify doesn't look good because of copying surface normals
				{
					roughness = clamp(roughness * saturate(sqr((1 - wet) * 2 - 1)), 0.01, 1); // decrease eoughness when wet, but only at shoreline, not deeper underwater (sand underwater shouldn't be shiny)
					f0 = lerp(f0, 0, wet); // decrease reflectance when wet (not shiny when fully underwater)
					N = normalize(lerp(N, facenormal, wet)); // blend to vertex normal when wet
				}
			}
		}

		transmission = lerp(material.GetTransmission(), 1, material.GetCloak());
		
		[branch]
		if (material.textures[TRANSMISSIONMAP].IsValid())
		{
			transmission *= texSampler.Sample(material.textures[TRANSMISSIONMAP], sam).r;
		}

		[branch]
		if (material.IsOcclusionEnabled_Secondary() && material.textures[OCCLUSIONMAP].IsValid())
		{
			occlusion *= texSampler.Sample(material.textures[OCCLUSIONMAP], sam).r;
		}



#ifdef SHEEN
		sheen.color = material.GetSheenColor();
		sheen.roughness = material.GetSheenRoughness();

		[branch]
		if (material.textures[SHEENCOLORMAP].IsValid())
		{
			sheen.color *= texSampler.Sample(material.textures[SHEENCOLORMAP], sam).rgb;
		}
		[branch]
		if (material.textures[SHEENROUGHNESSMAP].IsValid())
		{
			sheen.roughness *= texSampler.Sample(material.textures[SHEENROUGHNESSMAP], sam).a;
		}
#endif // SHEEN


#ifdef CLEARCOAT
		clearcoat.factor = material.GetClearcoat();
		clearcoat.roughness = material.GetClearcoatRoughness();
		clearcoat.N = facenormal;

		[branch]
		if (material.textures[CLEARCOATMAP].IsValid())
		{
			clearcoat.factor *= texSampler.Sample(material.textures[CLEARCOATMAP], sam).r;
		}
		[branch]
		if (material.textures[CLEARCOATROUGHNESSMAP].IsValid())
		{
			clearcoat.roughness *= texSampler.Sample(material.textures[CLEARCOATROUGHNESSMAP], sam).g;
		}
		[branch]
		if (material.textures[CLEARCOATNORMALMAP].IsValid() && geometry.vb_tan >= 0) // also check that tan is valid! (for TBN)
		{
			half3 clearcoatNormalMap = half3(texSampler.Sample(material.textures[CLEARCOATNORMALMAP], sam).rg, 1);

			clearcoatNormalMap = clearcoatNormalMap * 2 - 1;
			clearcoat.N = mul(clearcoatNormalMap, TBN);
		}

		clearcoat.N = normalize(clearcoat.N);

#endif // CLEARCOAT

		float3 pre0;
		float3 pre1;
		float3 pre2;
		[branch]
		if (geometry.vb_pre >= 0)
		{
			Buffer<float4> buf = bindless_buffers_float4[MakeUniformResourceIndex(geometry.vb_pre)];
			pre0 = buf[i0].xyz;
			pre1 = buf[i1].xyz;
			pre2 = buf[i2].xyz;
		}
		else
		{
			pre0 = data0.xyz;
			pre1 = data1.xyz;
			pre2 = data2.xyz;
		}

#ifdef SURFACE_LOAD_ENABLE_WIND
		// Need interpolated wind transform:
		pre0 = mul(inst.transformPrev.GetMatrix(), float4(pre0, 1)).xyz;
		pre1 = mul(inst.transformPrev.GetMatrix(), float4(pre1, 1)).xyz;
		pre2 = mul(inst.transformPrev.GetMatrix(), float4(pre2, 1)).xyz;
		
		[branch]
		if (material.IsUsingWind())
		{
			pre0 += sample_wind_prev(pre0, data0.w);
			pre1 += sample_wind_prev(pre1, data1.w);
			pre2 += sample_wind_prev(pre2, data2.w);
		}
		pre = attribute_at_bary(pre0, pre1, pre2, bary);
#else
		// Simplified matrix transform is allowed without wind:
		pre = attribute_at_bary(pre0, pre1, pre2, bary);
		pre = mul(inst.transformPrev.GetMatrix(), float4(pre, 1)).xyz;
#endif // SURFACE_LOAD_ENABLE_WIND

		update();
	}

	bool load(in PrimitiveID prim, in float2 barycentrics)
	{
		if (!preload_internal(prim))
			return false;

		bary = barycentrics;
		P = attribute_at_bary(data0.xyz, data1.xyz, data2.xyz, bary);
		P = mul(inst.transform.GetMatrix(), float4(P, 1)).xyz;

		load_internal();
		return true;
	}
	bool load(in PrimitiveID prim, in float3 rayOrigin, in float3 rayDirection)
	{
#ifdef SURFACE_LOAD_QUAD_DERIVATIVES
		return load(prim, rayOrigin, rayDirection, QuadReadAcrossX(rayDirection), QuadReadAcrossY(rayDirection));
#else
		return load(prim, rayOrigin, rayDirection, 0, 0);
#endif // SURFACE_LOAD_QUAD_DERIVATIVES
	}
	bool load(in PrimitiveID prim, in float3 rayOrigin, in float3 rayDirection, in float3 rayDirection_quad_x, in float3 rayDirection_quad_y, in uint flatTileIndex = 0)
	{
		if (!preload_internal(prim))
			return false;

		float3 P0 = mul(inst.transform.GetMatrix(), float4(data0.xyz, 1)).xyz;
		float3 P1 = mul(inst.transform.GetMatrix(), float4(data1.xyz, 1)).xyz;
		float3 P2 = mul(inst.transform.GetMatrix(), float4(data2.xyz, 1)).xyz;

#ifdef SURFACE_LOAD_ENABLE_WIND
		[branch]
		if (material.IsUsingWind())
		{
			P0 += sample_wind(P0, data0.w);
			P1 += sample_wind(P1, data1.w);
			P2 += sample_wind(P2, data2.w);
		}
#endif // SURFACE_LOAD_ENABLE_WIND

		// Factor out triangle-constant Moller-Trumbore terms across center and quad rays:
		const float3 v0v1 = P1 - P0;
		const float3 v0v2 = P2 - P0;
		const float3 tvec = rayOrigin - P0;
		const float3 qvec = cross(tvec, v0v1);

		const float3 pvec = cross(rayDirection, v0v2);
		const float det = dot(v0v1, pvec);
		is_backface = det > 0;
		const float det_rcp = rcp(det);
		bary = float2(dot(tvec, pvec), dot(rayDirection, qvec)) * det_rcp;
		hit_depth = dot(v0v2, qvec) * det_rcp;
		P = rayOrigin + rayDirection * hit_depth;
		V = -rayDirection;

#ifdef SURFACE_LOAD_QUAD_DERIVATIVES
		const float3 pvec_x = cross(rayDirection_quad_x, v0v2);
		const float2 bary_quad_x = float2(dot(tvec, pvec_x), dot(rayDirection_quad_x, qvec)) * rcp(dot(v0v1, pvec_x));
		const float3 pvec_y = cross(rayDirection_quad_y, v0v2);
		const float2 bary_quad_y = float2(dot(tvec, pvec_y), dot(rayDirection_quad_y, qvec)) * rcp(dot(v0v1, pvec_y));
		bary_dx = bary - bary_quad_x;
		bary_dy = bary - bary_quad_y;
		P_dx = v0v1 * bary_dx.x + v0v2 * bary_dx.y;
		P_dy = v0v1 * bary_dy.x + v0v2 * bary_dy.y;
#endif // SURFACE_LOAD_QUAD_DERIVATIVES

		load_internal(flatTileIndex);
		return true;
	}
};

#endif // WI_SURFACE_HF

#ifndef WI_SHADING_HF
#define WI_SHADING_HF
#include "globals.hlsli"
#include "surfaceHF.hlsli"
#include "lightingHF.hlsli"
#include "brdf.hlsli"
#include "ShaderInterop_SurfelGI.h"
#include "ShaderInterop_DDGI.h"
#include "capsuleShadowHF.hlsli"

inline void LightMapping(in int lightmap, in float2 ATLAS, inout Lighting lighting, inout Surface surface)
{
	[branch]
	if (lightmap >= 0)
	{
#ifdef PRIMITIVEID_UNIFORM
		Texture2D<half4> texture_lightmap = bindless_textures_half4[descriptor_index(lightmap)];
#else
		Texture2D<half4> texture_lightmap = bindless_textures_half4[NonUniformResourceIndex(descriptor_index(lightmap))];
#endif // PRIMITIVEID_UNIFORM

#ifdef LIGHTMAP_QUALITY_BICUBIC
		lighting.indirect.diffuse = SampleTextureCatmullRom(texture_lightmap, sampler_linear_clamp, ATLAS).rgb;
#else
		lighting.indirect.diffuse = texture_lightmap.SampleLevel(sampler_linear_clamp, ATLAS, 0).rgb;
#endif // LIGHTMAP_QUALITY_BICUBIC

		surface.SetGIApplied(true);
	}
}

inline half3 PlanarReflection(in Surface surface, in half2 bumpColor)
{
	[branch]
	if (GetCamera().texture_reflection_index >= 0)
	{
		float4 reflectionUV = mul(GetCamera().reflection_view_projection, float4(surface.P, 1));
		reflectionUV.xy /= reflectionUV.w;
		reflectionUV.xy = clipspace_to_uv(reflectionUV.xy);
		return bindless_textures_half4[descriptor_index(GetCamera().texture_reflection_index)].SampleLevel(sampler_linear_clamp, reflectionUV.xy + bumpColor, 0).rgb;
	}
	return 0;
}

inline uint GetFlatTileIndex(min16uint2 pixel, ShaderCamera camera = GetCamera())
{
	const min16uint2 tileIndex = min16uint2(floor(pixel / TILED_CULLING_BLOCKSIZE));
	return flatten2D(tileIndex, camera.entity_culling_tilecount.xy) * SHADER_ENTITY_TILE_BUCKET_COUNT;
}

#if defined(SHADOW_MASK_ENABLED) && !defined(TRANSPARENT)
inline half LoadShadowMask(ShaderCamera camera, uint2 pixel, uint entity_index)
{
	const uint shadow_index = entity_index - lights().first_item();
	Texture2DArray<half4> mask = bindless_textures2DArray_half4[descriptor_index(camera.texture_rtshadow_index)];
	if (shadow_index < SHADOW_MASK_FILTERED_COUNT)
		return mask[uint3(pixel, shadow_index)].r;

	if (camera.options & SHADERCAMERA_OPTION_PACKED_SHADOWS)
	{
		// Each byte of the bucket occupies one pixel of the 2x2 trace footprint.
		const uint lane = (entity_index >> 3) & 3;
		const uint slice = SHADOW_MASK_FILTERED_COUNT + (entity_index >> 5);
		const int2 size = camera.internal_resolution / 2;
		const float2 pos = (pixel + 0.5) * camera.internal_resolution_rcp * size - 0.5;
		const int2 base = int2(floor(pos));

		// Unpack before interpolating, so neighboring lights never mix.
		float4 visibility;
		[unroll]
		for (uint i = 0; i < 4; ++i)
		{
			const int2 tap = clamp(base + int2(i & 1, i >> 1), 0, size - 1);
			const uint2 address = tap * 2 + uint2(lane & 1, lane >> 1);
			const uint bits = uint(round(mask[uint3(address, slice)].r * 255));
			visibility[i] = (bits & (1u << (entity_index & 7))) ? 0 : 1;
		}
		const float2 f = frac(pos);
		return lerp(lerp(visibility.x, visibility.y, f.x), lerp(visibility.z, visibility.w, f.x), f.y);
	}
	return 1;
}
#endif

inline void TiledLighting(inout Surface surface, inout Lighting lighting, uint flatTileIndex, ShaderCamera camera = GetCamera())
{
	if (camera.buffer_entitytiles_index < 0)
		return;
	if (camera.options & OPTION_BIT_FORCE_UNLIT)
		return;

#ifndef DISABLE_ENVMAPS
	// Apply environment maps:
	half4 envmapAccumulation = 0;

#ifndef DISABLE_LOCALENVPMAPS
	[branch]
	if (!probes().empty())
	{
		// Loop through envmap buckets in the tile:
		ShaderEntityIterator iterator = probes();
		for (uint bucket = iterator.first_bucket(); bucket <= iterator.last_bucket(); ++bucket)
		{
			uint bucket_bits = load_entitytile(camera, flatTileIndex + bucket);
			
#ifndef SURFACE_LOAD_QUAD_DERIVATIVES
			// Bucket scalarizer - Siggraph 2017 - Improved Culling [Michal Drobot]:
			bucket_bits = WaveReadLaneFirst(WaveActiveBitOr(bucket_bits));
#endif // SURFACE_LOAD_QUAD_DERIVATIVES

			bucket_bits = iterator.mask_entity(bucket, bucket_bits);

			[loop]
			while (WaveActiveAnyTrue(bucket_bits != 0 && envmapAccumulation.a < 0.99))
			{
				// Retrieve global entity index from local bucket, then remove bit from local bucket:
				const uint bucket_bit_index = firstbitlow(bucket_bits);
				bucket_bits &= bucket_bits - 1;
				
				const uint entity_index = bucket * 32 + bucket_bit_index;
				ShaderEntity probe = load_entity(entity_index);

				float3x4 probeProjection = load_entitymatrix(entity_index); // note: straight entity-matrix mapping ok
				TextureCube<half4> cubemap = bindless_cubemaps_half4[descriptor_index(probe.GetTextureIndex())];
					
				const half3 clipSpacePos = mul(probeProjection, float4(surface.P, 1)).xyz;
				const half3 uvw = box_to_uv(clipSpacePos.xyz);
				[branch]
				if (is_saturated(uvw))
				{
					const half4 envmapColor = EnvironmentReflection_Local(cubemap, surface, probe, probeProjection, clipSpacePos);
					// perform manual blending of probes:
					//  NOTE: they are sorted top-to-bottom, but blending is performed bottom-to-top
					envmapAccumulation.rgb = mad(1 - envmapAccumulation.a, envmapColor.a * envmapColor.rgb, envmapAccumulation.rgb);
					envmapAccumulation.a = mad(1 - envmapColor.a, envmapAccumulation.a, envmapColor.a);
				}

			}
		}
	}
#endif // DISABLE_LOCALENVPMAPS

	// Apply global envmap where there is no local envmap information:
	[branch]
	if (envmapAccumulation.a < 0.99)
	{
		envmapAccumulation.rgb = lerp(EnvironmentReflection_Global(surface), envmapAccumulation.rgb, envmapAccumulation.a);
	}
	lighting.indirect.specular += envmapAccumulation.rgb;
#endif // DISABLE_ENVMAPS

#ifndef DISABLE_VOXELGI
#ifdef TRANSPARENT // opaque tiled forward: voxel GI was rendered in separate pass
	VoxelGI(surface, lighting);
#endif // TRANSPARENT
#endif //DISABLE_VOXELGI

#ifndef TRANSPARENT
	[branch]
	if (!surface.IsGIApplied() && camera.texture_gi_diffuse_index >= 0)
	{
		lighting.indirect.diffuse = bindless_textures_half4[descriptor_index(camera.texture_gi_diffuse_index)][surface.pixel].rgb;
		surface.SetGIApplied(true);
	}
#endif // TRANSPARENT

#ifdef TRANSPARENT
	[branch]
	if (!surface.IsGIApplied() && (GetFrame().options & OPTION_BIT_SURFELGI_ENABLED) && GetScene().surfelgi.buffer >= 0)
	{
		lighting.indirect.diffuse = SampleSurfelGI(surface.P, surface.N);
		surface.SetGIApplied(true);
	}
#endif // TRANSPARENT

	[branch]
	if (GetScene().ddgi.probe_buffer >= 0)
	{
		// Note: even if GI is already applied, the dominant light dir is still computed by this!
		half3 irradiance = ddgi_sample_irradiance(surface.P, surface.N, surface.dominant_lightdir, surface.dominant_lightcolor);
		if (!surface.IsGIApplied())
		{
			lighting.indirect.diffuse = irradiance;
			surface.SetGIApplied(true);
		}
		
		SurfaceToLight surface_to_light;
		surface_to_light.create(surface, surface.dominant_lightdir);
		lighting.indirect.specular += max(0, BRDF_GetSpecular(surface, surface_to_light) * (float3)surface.dominant_lightcolor); // casting dominant_lightcolor to float3 fixes DDGI color overblown in DX12 when sky is black, I don't know why!
	}

#ifndef TRANSPARENT
#ifndef PREPASS
#ifndef WATER
#ifndef ENVMAPRENDERING
#ifndef CARTOON
	[branch]
	if (camera.texture_ao_index >= 0)
	{
		surface.occlusion *= bindless_textures_half4[descriptor_index(camera.texture_ao_index)].SampleLevel(sampler_linear_clamp, (surface.pixel + 0.5) * camera.internal_resolution_rcp, 0).r;
	}
#ifndef DISABLE_ENVMAPS
	[branch]
	if (camera.texture_gi_specular_index >= 0)
	{
		half4 gi_specular = bindless_textures_half4[descriptor_index(camera.texture_gi_specular_index)][surface.pixel];
		lighting.indirect.specular = gi_specular.rgb * surface.F + lighting.indirect.specular * (1 - gi_specular.a);
	}
#endif // DISABLE_ENVMAPS
#endif // CARTOON
#endif // ENVMAPRENDERING
#endif // WATER
#endif // PREPASS
#endif // TRANSPARENT
	
	[branch]
	if (!directional_lights().empty())
	{
		// Directional lights are not culled, so simply iterate through each one:
		ShaderEntityIterator iterator = directional_lights();
		for (uint entity_index = iterator.first_item(); entity_index < iterator.end_item(); ++entity_index)
		{
			ShaderEntity light = load_entity(entity_index);
			if (light.IsStaticLight())
				continue;

			half shadow_mask = 1;
#if defined(SHADOW_MASK_ENABLED) && !defined(TRANSPARENT)
			[branch]
			if (surface.IsReceiveShadow() && light.IsCastingShadow() && (GetFrame().options & OPTION_BIT_SHADOW_MASK) && (camera.options & SHADERCAMERA_OPTION_USE_SHADOW_MASK) && camera.texture_rtshadow_index >= 0)
			{
				shadow_mask = LoadShadowMask(camera, surface.pixel, entity_index);
				if (shadow_mask <= 0.001 && surface.sss.a <= 1)
					continue;
			}
#endif // SHADOW_MASK_ENABLED && !TRANSPARENT

			light_directional(light, surface, lighting, shadow_mask);
		}
	}

#if defined(SHADOW_MASK_ENABLED) && !defined(TRANSPARENT)
	const bool use_shadow_mask = surface.IsReceiveShadow() && (GetFrame().options & OPTION_BIT_SHADOW_MASK) && (camera.options & SHADERCAMERA_OPTION_USE_SHADOW_MASK) && camera.texture_rtshadow_index >= 0;
#endif // SHADOW_MASK_ENABLED && !TRANSPARENT

	[branch]
	if (!spotlights().empty())
	{
		// Loop through light buckets in the tile:
		ShaderEntityIterator iterator = spotlights();
		for (uint bucket = iterator.first_bucket(); bucket <= iterator.last_bucket(); ++bucket)
		{
			uint bucket_bits = load_entitytile(camera, flatTileIndex + bucket);

#ifndef SURFACE_LOAD_QUAD_DERIVATIVES
			// Bucket scalarizer - Siggraph 2017 - Improved Culling [Michal Drobot]:
			bucket_bits = WaveReadLaneFirst(WaveActiveBitOr(bucket_bits));
#endif // SURFACE_LOAD_QUAD_DERIVATIVES

			bucket_bits = iterator.mask_entity(bucket, bucket_bits);

			[loop]
			while (bucket_bits != 0)
			{
				// Retrieve global entity index from local bucket, then remove bit from local bucket:
				const uint bucket_bit_index = firstbitlow(bucket_bits);
				bucket_bits &= bucket_bits - 1;

				const uint entity_index = bucket * 32 + bucket_bit_index;
				ShaderEntity light = load_entity(entity_index);

				if ((light.layerMask & surface.layerMask) == 0)
					continue;

				half shadow_mask = 1;
#if defined(SHADOW_MASK_ENABLED) && !defined(TRANSPARENT)
				[branch]
				if (use_shadow_mask && light.IsCastingShadow())
				{
					shadow_mask = LoadShadowMask(camera, surface.pixel, entity_index);
					if (shadow_mask <= 0.001 && surface.sss.a <= 1)
						continue;
				}
#endif // SHADOW_MASK_ENABLED && !TRANSPARENT

				light_spot(light, surface, lighting, shadow_mask);
			}
		}
	}

	[branch]
	if (!pointlights().empty())
	{
		// Loop through light buckets in the tile:
		ShaderEntityIterator iterator = pointlights();
		for (uint bucket = iterator.first_bucket(); bucket <= iterator.last_bucket(); ++bucket)
		{
			uint bucket_bits = load_entitytile(camera, flatTileIndex + bucket);

#ifndef SURFACE_LOAD_QUAD_DERIVATIVES
			// Bucket scalarizer - Siggraph 2017 - Improved Culling [Michal Drobot]:
			bucket_bits = WaveReadLaneFirst(WaveActiveBitOr(bucket_bits));
#endif // SURFACE_LOAD_QUAD_DERIVATIVES

			bucket_bits = iterator.mask_entity(bucket, bucket_bits);

			[loop]
			while (bucket_bits != 0)
			{
				// Retrieve global entity index from local bucket, then remove bit from local bucket:
				const uint bucket_bit_index = firstbitlow(bucket_bits);
				bucket_bits &= bucket_bits - 1;

				const uint entity_index = bucket * 32 + bucket_bit_index;
				ShaderEntity light = load_entity(entity_index);

				if ((light.layerMask & surface.layerMask) == 0)
					continue;

				half shadow_mask = 1;
#if defined(SHADOW_MASK_ENABLED) && !defined(TRANSPARENT)
				[branch]
				if (use_shadow_mask && light.IsCastingShadow())
				{
					shadow_mask = LoadShadowMask(camera, surface.pixel, entity_index);
					if (shadow_mask <= 0.001 && surface.sss.a <= 1)
						continue;
				}
#endif // SHADOW_MASK_ENABLED && !TRANSPARENT

				light_point(light, surface, lighting, shadow_mask);
			}
		}
	}

#ifndef DISABLE_AREA_LIGHTS
	[branch]
	if (!rectlights().empty())
	{
		// Loop through light buckets in the tile:
		ShaderEntityIterator iterator = rectlights();
		for (uint bucket = iterator.first_bucket(); bucket <= iterator.last_bucket(); ++bucket)
		{
			uint bucket_bits = load_entitytile(camera, flatTileIndex + bucket);

#ifndef SURFACE_LOAD_QUAD_DERIVATIVES
			// Bucket scalarizer - Siggraph 2017 - Improved Culling [Michal Drobot]:
			bucket_bits = WaveReadLaneFirst(WaveActiveBitOr(bucket_bits));
#endif // SURFACE_LOAD_QUAD_DERIVATIVES

			bucket_bits = iterator.mask_entity(bucket, bucket_bits);

			[loop]
			while (bucket_bits != 0)
			{
				// Retrieve global entity index from local bucket, then remove bit from local bucket:
				const uint bucket_bit_index = firstbitlow(bucket_bits);
				bucket_bits &= bucket_bits - 1;

				const uint entity_index = bucket * 32 + bucket_bit_index;
				ShaderEntity light = load_entity(entity_index);

				if ((light.layerMask & surface.layerMask) == 0)
					continue;

				half shadow_mask = 1;
#if defined(SHADOW_MASK_ENABLED) && !defined(TRANSPARENT)
				[branch]
				if (use_shadow_mask && light.IsCastingShadow())
				{
					shadow_mask = LoadShadowMask(camera, surface.pixel, entity_index);
					if (shadow_mask <= 0.001 && surface.sss.a <= 1)
						continue;
				}
#endif // SHADOW_MASK_ENABLED && !TRANSPARENT

				light_rect(light, surface, lighting, shadow_mask);
			}
		}
	}
#endif // DISABLE_AREA_LIGHTS

	// Capsule shadows and capsule reflection blockers:
	[branch]
	if ((GetFrame().options & OPTION_BIT_CAPSULE_SHADOW_ENABLED) && !surface.IsCapsuleShadowDisabled() && !forces().empty()) // capsule shadows are contained in forces array for now...
	{
		half4 occlusion_cone = half4(surface.dominant_lightdir, GetCapsuleShadowAngle());
		half4 reflection_cone = half4(surface.R, max(0.01, surface.roughness));
		half capsuleshadow = 1;
		half capsulereflection = 1;
		
		// Loop through entity buckets in the tile:
		ShaderEntityIterator iterator = forces();
		for (uint bucket = iterator.first_bucket(); bucket <= iterator.last_bucket(); ++bucket)
		{
			uint bucket_bits = load_entitytile(camera, flatTileIndex + bucket);

#ifndef SURFACE_LOAD_QUAD_DERIVATIVES
			// Bucket scalarizer - Siggraph 2017 - Improved Culling [Michal Drobot]:
			bucket_bits = WaveReadLaneFirst(WaveActiveBitOr(bucket_bits));
#endif // SURFACE_LOAD_QUAD_DERIVATIVES

			bucket_bits = iterator.mask_entity(bucket, bucket_bits);

			[loop]
			while (bucket_bits != 0)
			{
				// Retrieve global entity index from local bucket, then remove bit from local bucket:
				const uint bucket_bit_index = firstbitlow(bucket_bits);
				bucket_bits &= bucket_bits - 1;
				
				const uint entity_index = bucket * 32 + bucket_bit_index;
				ShaderEntity entity = load_entity(entity_index);
				if ((entity.GetFlags() & ENTITY_FLAG_CAPSULE_SHADOW_COLLIDER) == 0)
					continue;
			
				float3 A = entity.position;
				float3 B = entity.GetColliderTip();
				half radius = entity.GetRange() * CAPSULE_SHADOW_BOLDEN;
				half occ = directionalOcclusionCapsule(surface.P, A, B, radius, occlusion_cone);
				half ref = directionalOcclusionCapsule(surface.P, A, B, radius, reflection_cone);

				// attenuation based on capsule-sphere:
				float3 center = lerp(A, B, 0.5);
				half range = distance(center, A) + radius + CAPSULE_SHADOW_AFFECTION_RANGE;
				half range2 = range * range;
				occ = 1 - saturate((1 - occ) * saturate(attenuation_pointlight(distance_squared(surface.P, center), range, entity.GetRange2Rcp())));
				ref = 1 - saturate((1 - ref) * saturate(attenuation_pointlight(distance_squared(closest_point_on_line(surface.P, surface.P + surface.R, center), center), range, entity.GetRange2Rcp())));
			
				capsuleshadow *= occ;
				capsulereflection *= ref;
			}
		}
		
		capsuleshadow = lerp(capsuleshadow, 1, GetCapsuleShadowFade());
		capsuleshadow = saturate(capsuleshadow);
		surface.occlusion *= capsuleshadow;

#ifndef PLANARREFLECTION
		capsulereflection = sqr(capsulereflection);
		capsulereflection = lerp(capsulereflection, 1, GetCapsuleShadowFade());
		lighting.direct.specular *= capsulereflection;
		lighting.indirect.specular *= capsulereflection;
#endif // PLANARREFLECTION
	}

}

inline void TiledDecals(inout Surface surface, inout half4 surfaceMap, SamplerState sam, uint flatTileIndex, ShaderCamera camera)
{
	surface.apply_tiled_decals(surfaceMap, sam, flatTileIndex, camera);
}

inline void ApplyFog(in float distance, float3 V, inout half4 color)
{
	const half4 fog = GetFog(distance, GetCamera().position, -V);
	//color.rgb = (1.0 - fog.a) * color.rgb + fog.rgb; // premultiplied fog
	color.rgb = lerp(color.rgb, fog.rgb, fog.a); // non-premultiplied fog
}

inline void ApplyAerialPerspective(float2 uv, float3 P, inout half4 color)
{
	if (GetFrame().options & OPTION_BIT_REALISTIC_SKY_AERIAL_PERSPECTIVE)
	{
		const half4 AP = GetAerialPerspectiveTransmittance(uv, P, GetCamera().position, texture_cameravolumelut);
		color.rgb = color.rgb * (1.0 - AP.a) + AP.rgb;
	}
}

// Handle transparency effects in opaque render pass:
//	alpha		: the transparency value of the surface
//	alphaTest	: user specified alpha cutoff value
//	dithering	: additional transparency that will be used for dithering or multisampled coverage modifier
//	svposition	: SV_Position system value pixel shader input
//
//	returns bitmask that can be used for SV_Coverage output from pixel shader
inline uint AlphaToCoverage(half alpha, half alphaTest, half dithering, float4 svposition)
{
	if (GetFrame().options & OPTION_BIT_TEMPORALAA_ENABLED)
	{
		// When Temporal AA is enabled, dither the alpha mask with animated blue noise:
		if (alphaTest > 0 || dithering > 0)
		{
			alpha -= dithering + blue_noise(svposition.xy, svposition.w).x / GetCamera().sample_count;
		}
	}
	else if (GetCamera().sample_count > 1)
	{
		// Multisampled transparency:
		//	alphaTest is not made, pure alpha is used for sample mask
		//	dithering is modifying final alpha
		alpha -= dithering;
	}
	else
	{
		// Without Temporal AA and MSAA, regular alpha test behaviour will be used:
		//	emulate clip() behaviour with combined alpha test and dithering
		const half cutout_pattern = dither(svposition.xy) - dithering;
		if (cutout_pattern < 0)
		{
			alpha = 0;
		}
		alpha -= alphaTest;
	}

	if (alpha > 0)
	{
#ifdef TRANSPARENT
		// Transparent render pass:
		//	still clips alpha = 0 but for any alpha it will use blending and full coverage
		//	otherwise the alpha would do blending and coverage which doubles the alpha effect in multisampling
		return ~0u;
#else
		return ~0u >> (31u - uint(alpha * GetCamera().sample_count));
#endif // TRANSPARENT
	}
	return 0;
}

half4 InteriorMapping(in float3 P, in float3 N, in float3 V, in ShaderMaterial material, in ShaderMeshInstance meshinstance)
{
	[branch]
	if (!material.textures[BASECOLORMAP].IsValid())
		return 0;
	
	TextureCube<half4> cubemap = bindless_cubemaps_half4[descriptor_index(material.textures[BASECOLORMAP].texture_descriptor)];

	// Note: there is some heavy per-pixel matrix math here (mul, inverse, decompose) by intention
	//	to not increase common structure sizes for single shader that would require these things!
		
	half3 scale = material.GetInteriorScale();
	half3 offset = material.GetInteriorOffset();
	float4x4 modMatrix = float4x4(
		scale.x, 0, 0, offset.x,
		0, scale.y, 0, offset.y,
		0, 0, scale.z, offset.z,
		0, 0, 0, 1
	);
	float4x4 interiorTransform = mul(meshinstance.transformRaw.GetMatrix(), modMatrix);
	float4x4 interiorProjection = inverse(interiorTransform);
	const float3 clipSpacePos = mul(interiorProjection, float4(P, 1)).xyz; // needs fp32 if offset is used

	// We can handle distortion by normals with refract:
	half3 R = refract(-V, N, 1 - material.GetRefraction());

	// This part is exactly like the local environment probes parallax correction:
	half3 RayLS = mul((half3x3)interiorProjection, R);
	half3 FirstPlaneIntersect = (1 - clipSpacePos) / RayLS;
	half3 SecondPlaneIntersect = (-1 - clipSpacePos) / RayLS;
	half3 FurthestPlane = max(FirstPlaneIntersect, SecondPlaneIntersect);
	half Distance = min(FurthestPlane.x, min(FurthestPlane.y, FurthestPlane.z));
	half3 R_parallaxCorrected = P - meshinstance.center + R * Distance;

	// By rotating the sampling vector I fix the cube projection to the object's rotation:
	float3 t, s;
	float4 r;
	decompose(interiorProjection, t, r, s);
	R_parallaxCorrected = rotate_vector(R_parallaxCorrected, r);

	half2 rot_sincos = material.GetInteriorSinCos();
	float3x3 rotMatrix = float3x3(
		rot_sincos.y, 0, -rot_sincos.x,
		0, 1, 0,
		rot_sincos.x, 0, rot_sincos.y
	);
	R_parallaxCorrected = mul(rotMatrix, R_parallaxCorrected);

	return cubemap.SampleLevel(sampler_linear_clamp, R_parallaxCorrected, 0);
}

#endif // WI_SHADING_HF

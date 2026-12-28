#include "wiScene_Components.h"
#include "wiTextureHelper.h"
#include "wiResourceManager.h"
#include "wiPhysics.h"
#include "wiRenderer.h"
#include "wiJobSystem.h"
#include "wiSpinLock.h"
#include "wiHelper.h"
#include "wiBacklog.h"
#include "wiTimer.h"
#include "wiUnorderedMap.h"
#include "wiLua.h"

#include "Utility/meshoptimizer/meshoptimizer.h"
#define CLUSTERLOD_IMPLEMENTATION
#include "Utility/meshoptimizer/clusterlod.h"

#if __has_include("OpenImageDenoise/oidn.hpp")
#include "OpenImageDenoise/oidn.hpp"
#if OIDN_VERSION_MAJOR >= 2
#define OPEN_IMAGE_DENOISE
#ifdef _WIN32
#pragma comment(lib,"OpenImageDenoise.lib")
#endif
// Also provide the required DLL files from OpenImageDenoise release near the exe!
#endif // OIDN_VERSION_MAJOR >= 2
#endif // __has_include("OpenImageDenoise/oidn.hpp")

using namespace wi::ecs;
using namespace wi::enums;
using namespace wi::graphics;
using namespace wi::primitive;

namespace wi::scene
{


	XMFLOAT3 TransformComponent::GetPosition() const
	{
		return wi::math::GetPosition(world);
	}
	XMFLOAT4 TransformComponent::GetRotation() const
	{
		XMFLOAT4 rotation;
		XMStoreFloat4(&rotation, GetRotationV());
		return rotation;
	}
	XMFLOAT3 TransformComponent::GetScale() const
	{
		XMFLOAT3 scale;
		XMStoreFloat3(&scale, GetScaleV());
		return scale;
	}
	XMVECTOR TransformComponent::GetPositionV() const
	{
		return XMLoadFloat3((XMFLOAT3*)&world._41);
	}
	XMVECTOR TransformComponent::GetRotationV() const
	{
		XMVECTOR S, R, T;
		XMMatrixDecompose(&S, &R, &T, XMLoadFloat4x4(&world));
		return R;
	}
	XMVECTOR TransformComponent::GetScaleV() const
	{
		XMVECTOR S, R, T;
		XMMatrixDecompose(&S, &R, &T, XMLoadFloat4x4(&world));
		return S;
	}
	XMMATRIX TransformComponent::GetLocalMatrix() const
	{
		XMVECTOR S_local = XMLoadFloat3(&scale_local);
		XMVECTOR R_local = XMLoadFloat4(&rotation_local);
		XMVECTOR T_local = XMLoadFloat3(&translation_local);
		return
			XMMatrixScalingFromVector(S_local) *
			XMMatrixRotationQuaternion(R_local) *
			XMMatrixTranslationFromVector(T_local);
	}
	XMFLOAT3 TransformComponent::GetForward() const
	{
		return wi::math::GetForward(world);
	}
	XMFLOAT3 TransformComponent::GetUp() const
	{
		return wi::math::GetUp(world);
	}
	XMFLOAT3 TransformComponent::GetRight() const
	{
		return wi::math::GetRight(world);
	}
	XMVECTOR TransformComponent::GetForwardV() const
	{
		XMFLOAT3 v = wi::math::GetForward(world);
		return XMLoadFloat3(&v);
	}
	XMVECTOR TransformComponent::GetUpV() const
	{
		XMFLOAT3 v = wi::math::GetUp(world);
		return XMLoadFloat3(&v);
	}
	XMVECTOR TransformComponent::GetRightV() const
	{
		XMFLOAT3 v = wi::math::GetRight(world);
		return XMLoadFloat3(&v);
	}
	void TransformComponent::GetPositionRotationScale(XMFLOAT3& position, XMFLOAT4& rotation, XMFLOAT3& scale) const
	{
		XMVECTOR S, R, T;
		XMMatrixDecompose(&S, &R, &T, XMLoadFloat4x4(&world));
		XMStoreFloat3(&position, T);
		XMStoreFloat4(&rotation, R);
		XMStoreFloat3(&scale, S);
	}
	void TransformComponent::UpdateTransform()
	{
		if (IsDirty())
		{
			SetDirty(false);

			XMStoreFloat4x4(&world, GetLocalMatrix());
		}
	}
	void TransformComponent::UpdateTransform_Parented(const TransformComponent& parent)
	{
		XMMATRIX W = GetLocalMatrix();
		XMMATRIX W_parent = XMLoadFloat4x4(&parent.world);
		W = W * W_parent;

		XMStoreFloat4x4(&world, W);
	}
	void TransformComponent::ApplyTransform()
	{
		SetDirty();

		XMVECTOR S, R, T;
		XMMatrixDecompose(&S, &R, &T, XMLoadFloat4x4(&world));
		XMStoreFloat3(&scale_local, S);
		XMStoreFloat4(&rotation_local, R);
		XMStoreFloat3(&translation_local, T);
	}
	void TransformComponent::ClearTransform()
	{
		SetDirty();
		scale_local = XMFLOAT3(1, 1, 1);
		rotation_local = XMFLOAT4(0, 0, 0, 1);
		translation_local = XMFLOAT3(0, 0, 0);
	}
	void TransformComponent::Translate(const XMFLOAT3& value)
	{
		SetDirty();
		translation_local.x += value.x;
		translation_local.y += value.y;
		translation_local.z += value.z;
	}
	void TransformComponent::Translate(const XMVECTOR& value)
	{
		XMFLOAT3 translation;
		XMStoreFloat3(&translation, value);
		Translate(translation);
	}
	void TransformComponent::RotateRollPitchYaw(const XMFLOAT3& value)
	{
		SetDirty();

		// This needs to be handled a bit differently
		XMVECTOR quat = XMLoadFloat4(&rotation_local);
		XMVECTOR x = XMQuaternionRotationRollPitchYaw(value.x, 0, 0);
		XMVECTOR y = XMQuaternionRotationRollPitchYaw(0, value.y, 0);
		XMVECTOR z = XMQuaternionRotationRollPitchYaw(0, 0, value.z);

		quat = XMQuaternionMultiply(x, quat);
		quat = XMQuaternionMultiply(quat, y);
		quat = XMQuaternionMultiply(z, quat);
		quat = XMQuaternionNormalize(quat);

		XMStoreFloat4(&rotation_local, quat);
	}
	void TransformComponent::RotateRollPitchYaw(const XMVECTOR& value)
	{
		XMFLOAT3 v;
		XMStoreFloat3(&v, value);
		RotateRollPitchYaw(v);
	}
	void TransformComponent::Rotate(const XMFLOAT4& quaternion)
	{
		SetDirty();

		XMVECTOR result = XMQuaternionMultiply(XMLoadFloat4(&rotation_local), XMLoadFloat4(&quaternion));
		result = XMQuaternionNormalize(result);
		XMStoreFloat4(&rotation_local, result);
	}
	void TransformComponent::Rotate(const XMVECTOR& quaternion)
	{
		XMFLOAT4 rotation;
		XMStoreFloat4(&rotation, quaternion);
		Rotate(rotation);
	}
	void TransformComponent::Scale(const XMFLOAT3& value)
	{
		SetDirty();
		scale_local.x *= value.x;
		scale_local.y *= value.y;
		scale_local.z *= value.z;
	}
	void TransformComponent::Scale(const XMVECTOR& value)
	{
		XMFLOAT3 scale;
		XMStoreFloat3(&scale, value);
		Scale(scale);
	}
	void TransformComponent::MatrixTransform(const XMFLOAT4X4& matrix)
	{
		MatrixTransform(XMLoadFloat4x4(&matrix));
	}
	void TransformComponent::MatrixTransform(const XMMATRIX& matrix)
	{
		SetDirty();

		XMVECTOR S;
		XMVECTOR R;
		XMVECTOR T;
		XMMatrixDecompose(&S, &R, &T, GetLocalMatrix() * matrix);

		XMStoreFloat3(&scale_local, S);
		XMStoreFloat4(&rotation_local, R);
		XMStoreFloat3(&translation_local, T);
	}
	void TransformComponent::Lerp(const TransformComponent& a, const TransformComponent& b, float t)
	{
		SetDirty();

		XMVECTOR aS, aR, aT;
		XMMatrixDecompose(&aS, &aR, &aT, XMLoadFloat4x4(&a.world));

		XMVECTOR bS, bR, bT;
		XMMatrixDecompose(&bS, &bR, &bT, XMLoadFloat4x4(&b.world));

		XMVECTOR S = XMVectorLerp(aS, bS, t);
		XMVECTOR R = XMQuaternionSlerp(aR, bR, t);
		XMVECTOR T = XMVectorLerp(aT, bT, t);

		XMStoreFloat3(&scale_local, S);
		XMStoreFloat4(&rotation_local, R);
		XMStoreFloat3(&translation_local, T);
	}
	void TransformComponent::CatmullRom(const TransformComponent& a, const TransformComponent& b, const TransformComponent& c, const TransformComponent& d, float t)
	{
		SetDirty();

		XMVECTOR aS, aR, aT;
		XMMatrixDecompose(&aS, &aR, &aT, XMLoadFloat4x4(&a.world));

		XMVECTOR bS, bR, bT;
		XMMatrixDecompose(&bS, &bR, &bT, XMLoadFloat4x4(&b.world));

		XMVECTOR cS, cR, cT;
		XMMatrixDecompose(&cS, &cR, &cT, XMLoadFloat4x4(&c.world));

		XMVECTOR dS, dR, dT;
		XMMatrixDecompose(&dS, &dR, &dT, XMLoadFloat4x4(&d.world));

		XMVECTOR T = XMVectorCatmullRom(aT, bT, cT, dT, t);

		XMVECTOR setupA;
		XMVECTOR setupB;
		XMVECTOR setupC;

		aR = XMQuaternionNormalize(aR);
		bR = XMQuaternionNormalize(bR);
		cR = XMQuaternionNormalize(cR);
		dR = XMQuaternionNormalize(dR);

		XMQuaternionSquadSetup(&setupA, &setupB, &setupC, aR, bR, cR, dR);
		XMVECTOR R = XMQuaternionSquad(bR, setupA, setupB, setupC, t);

		XMVECTOR S = XMVectorCatmullRom(aS, bS, cS, dS, t);

		XMStoreFloat3(&translation_local, T);
		XMStoreFloat4(&rotation_local, R);
		XMStoreFloat3(&scale_local, S);
	}

	void MaterialComponent::WriteShaderMaterial(ShaderMaterial* dest) const
	{
		using namespace wi::math;

		ShaderMaterial material = shader_material_null;
		material.baseColor = pack_half4(baseColor);
		material.emissive_cloak = pack_half4(XMFLOAT4(emissiveColor.x * emissiveColor.w, emissiveColor.y * emissiveColor.w, emissiveColor.z * emissiveColor.w, cloak));
		material.specular_chromatic = pack_half4(XMFLOAT4(specularColor.x * specularColor.w, specularColor.y * specularColor.w, specularColor.z * specularColor.w, chromatic_aberration));
		material.texMulAdd = texMulAdd;
		material.roughness_reflectance_metalness_refraction = pack_half4(roughness, reflectance, metalness, refraction);
		material.normalmap_pom_alphatest_displacement = pack_half4(normalMapStrength, parallaxOcclusionMapping, 1 - alphaRef, displacementMapping);
		XMFLOAT4 sss = subsurfaceScattering;
		sss.w = std::max(0.0f, sss.w);
		material.subsurfaceScattering = pack_half4(sss);

		if (shaderType == SHADERTYPE_WATER)
		{
			material.sheenColor_saturation = pack_half4(XMFLOAT4(1 - extinctionColor.x, 1 - extinctionColor.y, 1 - extinctionColor.z, saturation));
		}
		else
		{
			material.sheenColor_saturation = pack_half4(XMFLOAT4(sheenColor.x, sheenColor.y, sheenColor.z, saturation));
		}
		material.transmission_sheenroughness_clearcoat_clearcoatroughness = pack_half4(transmission, sheenRoughness, clearcoat, clearcoatRoughness);
		material.layerMask = layerMask;
		float _anisotropy_strength = 0;
		float _anisotropy_rotation_sin = 0;
		float _anisotropy_rotation_cos = 0;
		float _blend_with_terrain_height_rcp = 0;
		if (shaderType == SHADERTYPE_PBR_ANISOTROPIC)
		{
			_anisotropy_strength = clamp(anisotropy_strength, 0.0f, 0.99f);
			_anisotropy_rotation_sin = std::sin(anisotropy_rotation);
			_anisotropy_rotation_cos = std::cos(anisotropy_rotation);
		}
		if (blend_with_terrain_height > 0)
		{
			_blend_with_terrain_height_rcp = 1.0f / blend_with_terrain_height;
		}
		material.aniso_anisosin_anisocos_terrainblend = pack_half4(_anisotropy_strength, _anisotropy_rotation_sin, _anisotropy_rotation_cos, _blend_with_terrain_height_rcp);
		material.shaderType_meshblend = ((uint)shaderType & 0xFFFF) | (XMConvertFloatToHalf(mesh_blend) << 16u);
		material.userdata = userdata;

		if (shaderType == SHADERTYPE_INTERIORMAPPING)
		{
			// Note: the sss params are repurposed for this shader type
			material.subsurfaceScattering = pack_half4(interiorMappingScale.x, interiorMappingScale.y, interiorMappingScale.z, std::sin(interiorMappingRotation));
			material.specular_chromatic = pack_half4(interiorMappingOffset.x, interiorMappingOffset.y, interiorMappingOffset.z, std::cos(interiorMappingRotation));
		}

		material.options_stencilref = 0;
		if (IsUsingVertexColors())
		{
			material.options_stencilref |= SHADERMATERIAL_OPTION_BIT_USE_VERTEXCOLORS;
		}
		if (IsUsingSpecularGlossinessWorkflow())
		{
			material.options_stencilref |= SHADERMATERIAL_OPTION_BIT_SPECULARGLOSSINESS_WORKFLOW;
		}
		if (IsOcclusionEnabled_Primary())
		{
			material.options_stencilref |= SHADERMATERIAL_OPTION_BIT_OCCLUSION_PRIMARY;
		}
		if (IsOcclusionEnabled_Secondary())
		{
			material.options_stencilref |= SHADERMATERIAL_OPTION_BIT_OCCLUSION_SECONDARY;
		}
		if (IsUsingWind())
		{
			material.options_stencilref |= SHADERMATERIAL_OPTION_BIT_USE_WIND;
		}
		if (IsReceiveShadow())
		{
			material.options_stencilref |= SHADERMATERIAL_OPTION_BIT_RECEIVE_SHADOW;
		}
		if (IsCastingShadow())
		{
			material.options_stencilref |= SHADERMATERIAL_OPTION_BIT_CAST_SHADOW;
		}
		if (IsDoubleSided())
		{
			material.options_stencilref |= SHADERMATERIAL_OPTION_BIT_DOUBLE_SIDED;
		}
		if (GetFilterMask() & FILTER_TRANSPARENT)
		{
			material.options_stencilref |= SHADERMATERIAL_OPTION_BIT_TRANSPARENT;
		}
		if (userBlendMode == BLENDMODE_ADDITIVE)
		{
			material.options_stencilref |= SHADERMATERIAL_OPTION_BIT_ADDITIVE;
		}
		if (!IsVertexAODisabled())
		{
			material.options_stencilref |= SHADERMATERIAL_OPTION_BIT_USE_VERTEXAO;
		}
		if (IsCapsuleShadowDisabled())
		{
			material.options_stencilref |= SHADERMATERIAL_OPTION_BIT_CAPSULE_SHADOW_DISABLED;
		}

		material.options_stencilref |= wi::renderer::CombineStencilrefs(engineStencilRef, userStencilRef) << 24u;

		GraphicsDevice* device = wi::graphics::GetDevice();
		for (int i = 0; i < TEXTURESLOT_COUNT; ++i)
		{
			const MaterialComponent::TextureMap& texturemap = textures[i];
			material.textures[i].uvset_aniso_lodclamp = (texturemap.uvset & 1) | ((texturemap.virtual_anisotropy & 0x7F) << 1u) | (XMConvertFloatToHalf(texturemap.lod_clamp) << 16u);
			if (texturemap.resource.IsValid())
			{
				int subresource = -1;
				switch (i)
				{
				case BASECOLORMAP:
				case EMISSIVEMAP:
				case SPECULARMAP:
				case SHEENCOLORMAP:
					subresource = texturemap.resource.GetTextureSRGBSubresource();
					break;
				case SURFACEMAP:
					if (IsUsingSpecularGlossinessWorkflow())
					{
						subresource = texturemap.resource.GetTextureSRGBSubresource();
					}
					break;
				default:
					break;
				}
				material.textures[i].texture_descriptor = device->GetDescriptorIndex(texturemap.GetGPUResource(), SubresourceType::SRV, subresource);
			}
			else
			{
				material.textures[i].texture_descriptor = -1;
			}
			material.textures[i].sparse_residencymap_descriptor = textures[i].sparse_residencymap_descriptor;
			material.textures[i].sparse_feedbackmap_descriptor = textures[i].sparse_feedbackmap_descriptor;
		}

		// Do not use the cached sampler indices here, using this function doesn't rely on material update system which caches them
		if (sampler_descriptor < 0)
		{
			material.sampler_descriptor = device->GetDescriptorIndex(wi::renderer::GetSampler(wi::enums::SAMPLER_OBJECTSHADER));
		}
		else
		{
			material.sampler_descriptor = sampler_descriptor;
		}

		if (shaderType == SHADERTYPE_INTERIORMAPPING && textures[BASECOLORMAP].resource.IsValid() && !has_flag(textures[BASECOLORMAP].resource.GetTexture().GetDesc().misc_flags, ResourceMiscFlag::TEXTURECUBE))
		{
			// If the BASECOLORMAP slot is not a cubemap, then this will be invalid for the interior mapping shader:
			material.textures[BASECOLORMAP].texture_descriptor = -1;
		}

		std::memcpy(dest, &material, sizeof(ShaderMaterial)); // memcpy whole structure into mapped pointer to avoid read from uncached memory
	}
	void MaterialComponent::WriteShaderTextureSlot(ShaderMaterial* dest, int slot, int descriptor)
	{
		std::memcpy(&dest->textures[slot].texture_descriptor, &descriptor, sizeof(descriptor)); // memcpy into mapped pointer to avoid read from uncached memory
	}
	void MaterialComponent::WriteTextures(const wi::graphics::GPUResource** dest, int count) const
	{
		count = std::min(count, (int)TEXTURESLOT_COUNT);
		for (int i = 0; i < count; ++i)
		{
			dest[i] = textures[i].GetGPUResource();
		}
	}
	uint32_t MaterialComponent::GetFilterMask() const
	{
		if (IsCustomShader())
		{
			const wi::renderer::CustomShader* customShader = wi::renderer::FindCustomShader(customShaderID);
			if (customShader != nullptr)
			{
				return customShader->filterMask;
			}
		}
		if (shaderType == SHADERTYPE_WATER)
		{
			return FILTER_TRANSPARENT | FILTER_WATER;
		}
		if (transmission > 0 || cloak > 0)
		{
			return FILTER_TRANSPARENT;
		}
		if (userBlendMode == BLENDMODE_OPAQUE)
		{
			return FILTER_OPAQUE;
		}
		return FILTER_TRANSPARENT;
	}
	wi::resourcemanager::Flags MaterialComponent::GetTextureSlotResourceFlags(TEXTURESLOT slot)
	{
		wi::resourcemanager::Flags flags = wi::resourcemanager::Flags::NONE;
		if (!IsPreferUncompressedTexturesEnabled())
		{
			flags |= wi::resourcemanager::Flags::IMPORT_BLOCK_COMPRESSED;
		}
		if (!IsTextureStreamingDisabled())
		{
			flags |= wi::resourcemanager::Flags::STREAMING;
		}
		switch (slot)
		{
		case NORMALMAP:
		case CLEARCOATNORMALMAP:
			flags |= wi::resourcemanager::Flags::IMPORT_NORMALMAP;
			break;
		default:
			break;
		}
		return flags;
	}
	void MaterialComponent::CreateRenderData(bool force_recreate)
	{
		if (force_recreate)
		{
			for (uint32_t slot = 0; slot < TEXTURESLOT_COUNT; ++slot)
			{
				auto& textureslot = textures[slot];
				if (textureslot.resource.IsValid())
				{
					textureslot.resource.SetOutdated();
				}
			}
		}
		for (uint32_t slot = 0; slot < TEXTURESLOT_COUNT; ++slot)
		{
			auto& textureslot = textures[slot];
			if (!textureslot.name.empty())
			{
				wi::resourcemanager::Flags flags = GetTextureSlotResourceFlags(TEXTURESLOT(slot));
				textureslot.resource = wi::resourcemanager::Load(textureslot.name, flags);
			}
		}
	}
	uint32_t MaterialComponent::GetStencilRef() const
	{
		return wi::renderer::CombineStencilrefs(engineStencilRef, userStencilRef);
	}

	void MeshComponent::DeleteRenderData()
	{
		generalBufferOffsetAllocation = {};
		generalBufferOffsetAllocationAlias = {};
		generalBuffer = {};
		streamoutBuffer = {};
		deformBuffer = {};
		ib_provoke = {};
		ib_reorder = {};
		ib = {};
		vb_pos_wind = {};
		vb_nor = {};
		vb_tan = {};
		vb_uvs = {};
		vb_atl = {};
		vb_col = {};
		vb_bon = {};
		vb_clu = {};
		vb_bou = {};
		vb_lod = {};
		so_pos = {};
		so_nor = {};
		so_tan = {};
		so_pre = {};
		BLASes.clear();
		for (MorphTarget& morph : morph_targets)
		{
			morph.offset_pos = ~0ull;
			morph.offset_nor = ~0ull;
		}
	}
	void MeshComponent::CreateRenderData()
	{
		DeleteRenderData();

		GraphicsDevice* device = wi::graphics::GetDevice();

		if (vertex_tangents.empty() && !vertex_uvset_0.empty() && !vertex_normals.empty())
		{
			// Generate tangents if not found:
			uint32_t indexOffsetLOD0 = ~0u;
			uint32_t indexEndLOD0 = 0;
			uint32_t first_subset = 0;
			uint32_t last_subset = 0;
			GetLODSubsetRange(0, first_subset, last_subset);
			for (uint32_t subsetIndex = first_subset; subsetIndex < last_subset; ++subsetIndex)
			{
				const MeshComponent::MeshSubset& subset = subsets[subsetIndex];
				indexOffsetLOD0 = std::min(indexOffsetLOD0, subset.indexOffset);
				indexEndLOD0 = std::max(indexEndLOD0, subset.indexOffset + subset.indexCount);
			}
			if (indexOffsetLOD0 < indexEndLOD0)
			{
				const uint32_t indexCountLOD0 = indexEndLOD0 - indexOffsetLOD0;
				const uint32_t* indicesLOD0 = indices.data() + indexOffsetLOD0;
				wi::vector<XMFLOAT4> index_tangents(indexCountLOD0);
				meshopt_generateTangents((float*)index_tangents.data(), indicesLOD0, indexCountLOD0, (float*)vertex_positions.data(), vertex_positions.size(), sizeof(XMFLOAT3), (float*)vertex_normals.data(), sizeof(XMFLOAT3), (float*)vertex_uvset_0.data(), sizeof(XMFLOAT2));
				vertex_tangents.resize(vertex_positions.size());
				for (size_t i = 0; i < indexCountLOD0; ++i)
				{
					vertex_tangents[indicesLOD0[i]] = index_tangents[i];
				}
			}
		}

		wi::vector<uint32_t> reordered_indices;
		wi::vector<uint32_t> clod_indices;
		wi::vector<ShaderCluster> clusters;
		wi::vector<ShaderClusterBounds> cluster_bounds;
		wi::vector<ShaderClusterLOD> cluster_lods;
		cluster_ranges.clear();

		if (wi::renderer::IsMeshShaderAllowed())
		{
			const size_t max_vertices = MESHLET_VERTEX_COUNT;
			const size_t max_triangles = MESHLET_TRIANGLE_COUNT;
			const float cone_weight = 0.5f;

			auto create_cluster = [&](const unsigned int* meshlet_vertices, const unsigned char* meshlet_triangles, size_t vertex_count, size_t triangle_count) {
				meshopt_Bounds bounds = meshopt_computeMeshletBounds(
					meshlet_vertices,
					meshlet_triangles,
					triangle_count,
					&vertex_positions[0].x,
					vertex_positions.size(),
					sizeof(XMFLOAT3)
				);

				ShaderClusterBounds& clusterbound = cluster_bounds.emplace_back();
				clusterbound.sphere.center.x = bounds.center[0];
				clusterbound.sphere.center.y = bounds.center[1];
				clusterbound.sphere.center.z = bounds.center[2];
				clusterbound.sphere.radius = bounds.radius;
				clusterbound.cone_axis.x = -bounds.cone_axis[0];
				clusterbound.cone_axis.y = -bounds.cone_axis[1];
				clusterbound.cone_axis.z = -bounds.cone_axis[2];
				clusterbound.cone_cutoff = bounds.cone_cutoff;

				ShaderCluster& cluster = clusters.emplace_back();
				cluster.SetCounts((uint)triangle_count, (uint)vertex_count);
				cluster.triangleOffset = 0;
				for (size_t tri = 0; tri < triangle_count; ++tri)
				{
					cluster.SetTriangle(
						(uint)tri,
						meshlet_triangles[tri * 3 + 0],
						meshlet_triangles[tri * 3 + 1],
						meshlet_triangles[tri * 3 + 2]
					);
				}
				for (size_t vert = 0; vert < vertex_count; ++vert)
				{
					cluster.vertices[vert] = meshlet_vertices[vert];
				}
			};

			// Cluster LOD is not used for deforming geometry, because the simplification is computed on the bind pose:
			const bool cluster_lod = IsClusterLODEnabled() && !IsSkinned() && morph_targets.empty() && !IsDeformable();
			if (!cluster_lod)
			{
				reordered_indices = indices;
			}

			// Attributes for attribute-aware simplification: normals are weighted, UVs are only protected from collapsing across seams
			static constexpr size_t clod_attribute_stride = 5;
			static constexpr float clod_attribute_weights[] = { 0.5f, 0.5f, 0.5f };
			wi::vector<float> clod_attributes;
			wi::vector<unsigned char> clod_vertex_lock;
			wi::vector<unsigned int> clod_position_remap;
			if (cluster_lod)
			{
				clod_attributes.resize(vertex_positions.size() * clod_attribute_stride);
				for (size_t i = 0; i < vertex_positions.size(); ++i)
				{
					float* attributes = &clod_attributes[i * clod_attribute_stride];
					if (i < vertex_normals.size())
					{
						attributes[0] = vertex_normals[i].x;
						attributes[1] = vertex_normals[i].y;
						attributes[2] = vertex_normals[i].z;
					}
					if (i < vertex_uvset_0.size())
					{
						attributes[3] = vertex_uvset_0[i].x;
						attributes[4] = vertex_uvset_0[i].y;
					}
				}
				clod_vertex_lock.resize(vertex_positions.size());
				clod_position_remap.resize(vertex_positions.size());
				meshopt_generatePositionRemap(clod_position_remap.data(), &vertex_positions[0].x, vertex_positions.size(), sizeof(XMFLOAT3));
			}

			const uint32_t lod_count = GetLODCount();
			for (uint32_t lod = 0; lod < lod_count; ++lod)
			{
				uint32_t first_subset = 0;
				uint32_t last_subset = 0;
				GetLODSubsetRange(lod, first_subset, last_subset);

				if (cluster_lod)
				{
					// Each subset has its own cluster hierarchy, so vertices that are shared between subsets of this LOD are locked to avoid cracks between them:
					static constexpr uint32_t unused = ~0u;
					static constexpr uint32_t shared = ~0u - 1;
					wi::vector<uint32_t> owner(vertex_positions.size(), unused);
					for (uint32_t subsetIndex = first_subset; subsetIndex < last_subset; ++subsetIndex)
					{
						const MeshSubset& subset = subsets[subsetIndex];
						for (uint32_t i = 0; i < subset.indexCount; ++i)
						{
							uint32_t& o = owner[clod_position_remap[indices[subset.indexOffset + i]]];
							o = (o == unused || o == subsetIndex) ? subsetIndex : shared;
						}
					}
					for (size_t i = 0; i < vertex_positions.size(); ++i)
					{
						clod_vertex_lock[i] = owner[clod_position_remap[i]] == shared ? meshopt_SimplifyVertex_Lock : 0;
					}
				}

				for (uint32_t subsetIndex = first_subset; subsetIndex < last_subset; ++subsetIndex)
				{
					const MeshSubset& subset = subsets[subsetIndex];
					SubsetClusterRange& meshlet_range = cluster_ranges.emplace_back();

					if (subset.indexCount == 0)
						continue;

					if (cluster_lod)
					{
						meshlet_range.clusterOffset = (uint32_t)clusters.size();

						clodConfig config = clodDefaultConfig(max_triangles);
						config.max_vertices = max_vertices;

						clodMesh clod_mesh = {};
						clod_mesh.indices = &indices[subset.indexOffset];
						clod_mesh.index_count = subset.indexCount;
						clod_mesh.vertex_count = vertex_positions.size();
						clod_mesh.vertex_positions = &vertex_positions[0].x;
						clod_mesh.vertex_positions_stride = sizeof(XMFLOAT3);
						clod_mesh.vertex_attributes = clod_attributes.data();
						clod_mesh.vertex_attributes_stride = clod_attribute_stride * sizeof(float);
						clod_mesh.vertex_lock = clod_vertex_lock.data();
						clod_mesh.attribute_weights = clod_attribute_weights;
						clod_mesh.attribute_count = arraysize(clod_attribute_weights);
						clod_mesh.attribute_protect_mask = (1u << 3u) | (1u << 4u); // UV

						wi::vector<clodBounds> groups;
						wi::vector<ShaderClusterLOD> subset_lods;
						clodBuild(config, clod_mesh, [&](clodGroup group, const clodCluster* group_clusters, size_t group_cluster_count) {
							for (size_t i = 0; i < group_cluster_count; ++i)
							{
								const clodCluster& src = group_clusters[i];
								unsigned int meshlet_vertices[MESHLET_VERTEX_COUNT];
								unsigned char meshlet_triangles[MESHLET_TRIANGLE_COUNT * 3];
								const size_t vertex_count = clodLocalIndices(meshlet_vertices, meshlet_triangles, src.indices, src.index_count);
								create_cluster(meshlet_vertices, meshlet_triangles, vertex_count, src.index_count / 3);

								ShaderClusterLOD& dst = subset_lods.emplace_back();
								dst.simplified.center = XMFLOAT3(group.simplified.center);
								dst.simplified.radius = group.simplified.radius;
								dst.simplified_error = group.simplified.error;
								if (src.refined < 0)
								{
									// original geometry is always detailed enough:
									dst.refined = dst.simplified;
									dst.refined_error = 0;
								}
								else
								{
									const clodBounds& refined = groups[src.refined];
									dst.refined.center = XMFLOAT3(refined.center);
									dst.refined.radius = refined.radius;
									dst.refined_error = refined.error;
								}
								// the selection is only crack-free if the error is monotonic along the DAG:
								assert(dst.refined_error <= dst.simplified_error);
							}
							groups.push_back(group.simplified);
							return int(groups.size() - 1);
						});

						// Sort clusters of the subset by decreasing simplified error, this lets the amplification shader skip whole groups of clusters that are too detailed:
						const size_t count = subset_lods.size();
						wi::vector<uint32_t> order(count);
						for (uint32_t i = 0; i < (uint32_t)count; ++i)
						{
							order[i] = i;
						}
						std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) {
							return subset_lods[a].simplified_error > subset_lods[b].simplified_error;
						});
						wi::vector<ShaderCluster> sorted_clusters(count);
						wi::vector<ShaderClusterBounds> sorted_bounds(count);
						cluster_lods.resize(meshlet_range.clusterOffset + count);
						for (size_t i = 0; i < count; ++i)
						{
							sorted_clusters[i] = clusters[meshlet_range.clusterOffset + order[i]];
							sorted_bounds[i] = cluster_bounds[meshlet_range.clusterOffset + order[i]];
							cluster_lods[meshlet_range.clusterOffset + i] = subset_lods[order[i]];
						}
						std::copy(sorted_clusters.begin(), sorted_clusters.end(), clusters.begin() + meshlet_range.clusterOffset);
						std::copy(sorted_bounds.begin(), sorted_bounds.end(), cluster_bounds.begin() + meshlet_range.clusterOffset);

						// Append CLOD cluster triangles to the GPU index buffer so PrimitiveID::tri() can always read flat IB:
						for (size_t i = 0; i < count; ++i)
						{
							ShaderCluster& cluster = clusters[meshlet_range.clusterOffset + i];
							cluster.triangleOffset = uint32_t((indices.size() + clod_indices.size() - subset.indexOffset) / 3);
							const uint32_t tri_count = cluster.GetTriangleCount();
							for (uint32_t tri = 0; tri < tri_count; ++tri)
							{
								const uint3 t = cluster.GetTriangle(tri);
								clod_indices.push_back(cluster.vertices[t.x]);
								clod_indices.push_back(cluster.vertices[t.y]);
								clod_indices.push_back(cluster.vertices[t.z]);
							}
						}

						meshlet_range.clusterCount = (uint32_t)count;
						continue;
					}

					size_t max_meshlets = meshopt_buildMeshletsBound(subset.indexCount, max_vertices, max_triangles);
					std::vector<meshopt_Meshlet> meshopt_meshlets(max_meshlets);
					std::vector<unsigned int> meshlet_vertices(max_meshlets * max_vertices);
					std::vector<unsigned char> meshlet_triangles(max_meshlets * max_triangles * 3);

					size_t meshlet_count = meshopt_buildMeshlets(
						meshopt_meshlets.data(),
						meshlet_vertices.data(),
						meshlet_triangles.data(),
						&indices[subset.indexOffset],
						subset.indexCount,
						&vertex_positions[0].x,
						vertex_positions.size(),
						sizeof(XMFLOAT3),
						max_vertices,
						max_triangles,
						cone_weight
					);

					clusters.reserve(clusters.size() + meshlet_count);
					cluster_bounds.reserve(cluster_bounds.size() + meshlet_count);

					meshlet_range.clusterOffset = (uint32_t)clusters.size();
					meshlet_range.clusterCount = (uint32_t)meshlet_count;

					const meshopt_Meshlet& last = meshopt_meshlets[meshlet_count - 1];

					meshlet_vertices.resize(last.vertex_offset + last.vertex_count);
					meshlet_triangles.resize(last.triangle_offset + ((last.triangle_count * 3 + 3) & ~3));
					meshopt_meshlets.resize(meshlet_count);

					// Reorder this subset's GPU indices to match cluster order so PrimitiveID::tri() can always read flat IB:
					size_t write_index = subset.indexOffset;
					for (size_t i = 0; i < meshopt_meshlets.size(); ++i)
					{
						const meshopt_Meshlet& meshlet = meshopt_meshlets[i];
						meshopt_optimizeMeshlet(
							&meshlet_vertices[meshlet.vertex_offset],
							&meshlet_triangles[meshlet.triangle_offset],
							meshlet.triangle_count,
							meshlet.vertex_count
						);
						create_cluster(&meshlet_vertices[meshlet.vertex_offset], &meshlet_triangles[meshlet.triangle_offset], meshlet.vertex_count, meshlet.triangle_count);
						ShaderCluster& cluster = clusters.back();
						cluster.triangleOffset = uint32_t((write_index - subset.indexOffset) / 3);
						const uint32_t tri_count = cluster.GetTriangleCount();
						for (uint32_t tri = 0; tri < tri_count; ++tri)
						{
							const uint3 t = cluster.GetTriangle(tri);
							reordered_indices[write_index++] = cluster.vertices[t.x];
							reordered_indices[write_index++] = cluster.vertices[t.y];
							reordered_indices[write_index++] = cluster.vertices[t.z];
						}
					}
					assert(write_index == subset.indexOffset + subset.indexCount);
				}
			}
		}

		const wi::vector<uint32_t>& base_indices = reordered_indices.empty() ? indices : reordered_indices;

		// SV_PrimitiveID avoiding workaround: provoking vertex can refer to triangle index
		//	SV_PrimitiveID needs geometry shader emulation on some platforms (on PC is can happen automatically by driver), but with this that can be avoided.
		wi::vector<unsigned int> provoke(base_indices.size()); // mesh needs to be drawn with this as index buffer when SV_PrimitiveID is required
		wi::vector<unsigned int> reorder(vertex_positions.size() + base_indices.size() / 3); // This can be used as vertexID lookup from current index
		reorder.resize(meshopt_generateProvokingIndexBuffer(&provoke[0], &reorder[0], &base_indices[0], base_indices.size(), vertex_positions.size()));

		const size_t uv_count = std::max(vertex_uvset_0.size(), vertex_uvset_1.size());

		// Bounds computation:
		XMFLOAT3 _min = XMFLOAT3(std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max());
		XMFLOAT3 _max = XMFLOAT3(std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest());
		for (size_t i = 0; i < vertex_positions.size(); ++i)
		{
			const XMFLOAT3& pos = vertex_positions[i];
			_min = wi::math::Min(_min, pos);
			_max = wi::math::Max(_max, pos);
		}
		aabb = AABB(_min, _max);

		if (IsQuantizedPositionsDisabled())
		{
			position_format = vertex_windweights.empty() ? Vertex_POS32::FORMAT : Vertex_POS32W::FORMAT;
		}
		else
		{
			// Determine minimum precision for positions:
			const float target_precision = 1.0f / 1000.0f; // millimeter
			position_format = Vertex_POS16::FORMAT;
			for (size_t i = 0; i < vertex_positions.size(); ++i)
			{
				const XMFLOAT3& pos = vertex_positions[i];
				const uint8_t wind = vertex_windweights.empty() ? 0xFF : vertex_windweights[i];
				
				Vertex_POS16 v;
				v.FromFULL(aabb, pos, wind);
				XMFLOAT3 p = v.GetPOS(aabb);
				if (
					std::abs(p.x - pos.x) <= target_precision &&
					std::abs(p.y - pos.y) <= target_precision &&
					std::abs(p.z - pos.z) <= target_precision &&
					wind == v.GetWind()
					)
				{
					// success, continue to next vertex with 16 bits
					continue;
				}
				position_format = vertex_windweights.empty() ? Vertex_POS32::FORMAT : Vertex_POS32W::FORMAT; // failed, increase to 32 bits
				break; // since 32 bit is the max, we can bail out
			}

			if (IsFormatUnorm(position_format))
			{
				// This is done to avoid 0 scaling on any axis of the UNORM remap matrix of the AABB
				//	It specifically solves a problem with hardware raytracing which treats AABB with zero axis as invisible
				//	Also there was problem with using float epsilon value, it did not enough precision for raytracing
				constexpr float min_dim = 0.01f;
				if (aabb._max.x - aabb._min.x < min_dim)
				{
					aabb._max.x += min_dim;
					aabb._min.x -= min_dim;
				}
				if (aabb._max.y - aabb._min.y < min_dim)
				{
					aabb._max.y += min_dim;
					aabb._min.y -= min_dim;
				}
				if (aabb._max.z - aabb._min.z < min_dim)
				{
					aabb._max.z += min_dim;
					aabb._min.z -= min_dim;
				}
			}
		}

#ifdef __APPLE__
		if (position_format == Vertex_POS32::FORMAT)
		{
			// Apple Metal API can't do rgb32float format, so I add a wasted alpha channel for these cases:
			position_format = Vertex_POS32W::FORMAT;
		}
#endif // __APPLE__

		// Determine UV range for normalization:
		size_t uv_stride = sizeof(Vertex_UVS);
		Format uv_format = Vertex_UVS::FORMAT;
		if (!vertex_uvset_0.empty() || !vertex_uvset_1.empty())
		{
			const XMFLOAT2* uv0_stream = vertex_uvset_0.empty() ? vertex_uvset_1.data() : vertex_uvset_0.data();
			const XMFLOAT2* uv1_stream = vertex_uvset_1.empty() ? vertex_uvset_0.data() : vertex_uvset_1.data();

			uv_range_min = XMFLOAT2(std::numeric_limits<float>::max(), std::numeric_limits<float>::max());
			uv_range_max = XMFLOAT2(std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest());
			for (size_t i = 0; i < uv_count; ++i)
			{
				uv_range_max = wi::math::Max(uv_range_max, uv0_stream[i]);
				uv_range_max = wi::math::Max(uv_range_max, uv1_stream[i]);
				uv_range_min = wi::math::Min(uv_range_min, uv0_stream[i]);
				uv_range_min = wi::math::Min(uv_range_min, uv1_stream[i]);
			}

			if (std::abs(uv_range_max.x - uv_range_min.x) > 65536 || std::abs(uv_range_max.y - uv_range_min.y) > 65536)
			{
				// The bounding box of UVs is too large, fall back to full precision UVs:
				uv_stride = sizeof(Vertex_UVS32);
				uv_format = Vertex_UVS32::FORMAT;
			}
		}

		const size_t position_stride = GetFormatStride(position_format);

		GPUBufferDesc bd;
		if (device->CheckCapability(GraphicsDeviceCapability::CACHE_COHERENT_UMA))
		{
			// In UMA mode, it is better to create UPLOAD buffer, this avoids one copy from UPLOAD to DEFAULT
			bd.usage = Usage::UPLOAD;
		}
		else
		{
			bd.usage = Usage::DEFAULT;
		}
		bd.bind_flags = BindFlag::VERTEX_BUFFER | BindFlag::INDEX_BUFFER | BindFlag::SHADER_RESOURCE;
		bd.misc_flags = ResourceMiscFlag::BUFFER_RAW | ResourceMiscFlag::TYPED_FORMAT_CASTING | ResourceMiscFlag::NO_DEFAULT_DESCRIPTORS;
		if (device->CheckCapability(GraphicsDeviceCapability::RAYTRACING))
		{
			bd.misc_flags |= ResourceMiscFlag::RAY_TRACING;
		}
		const uint64_t alignment = device->GetMinOffsetAlignment(&bd);
		bd.size =
			align(uint64_t(vertex_positions.size() * position_stride), alignment) + // position will be first to have 0 offset for flexible alignment!
			align(uint64_t(provoke.size() * GetProvokingIndexStride()), alignment) +
			align(uint64_t(reorder.size() * GetIndexStride()), alignment) +
			align(uint64_t((indices.size() + clod_indices.size()) * GetIndexStride()), alignment) +
			align(uint64_t(vertex_normals.size() * sizeof(Vertex_NOR)), alignment) +
			align(uint64_t(vertex_tangents.size() * sizeof(Vertex_TAN)), alignment) +
			align(uint64_t(uv_count * uv_stride), alignment) +
			align(uint64_t(vertex_atlas.size() * sizeof(Vertex_TEX)), alignment) +
			align(uint64_t(vertex_colors.size() * sizeof(Vertex_COL)), alignment) +
			align(uint64_t(vertex_boneindices.size() * sizeof(Vertex_BON)), alignment) +
			align(uint64_t(vertex_boneindices2.size() * sizeof(Vertex_BON)), alignment)
			;

		constexpr Format morph_format = Format::R16G16B16A16_FLOAT;
		constexpr size_t morph_stride = GetFormatStride(morph_format);
		for (MorphTarget& morph : morph_targets)
		{
			if (!morph.vertex_positions.empty())
			{
				bd.size += align(uint64_t(vertex_positions.size() * morph_stride), alignment);
			}
			if (!morph.vertex_normals.empty())
			{
				bd.size += align(uint64_t(vertex_normals.size() * morph_stride), alignment);
			}
		}

		if (!clusters.empty())
		{
			bd.size = align(bd.size, uint64_t(sizeof(ShaderCluster)));
			bd.size = align(uint64_t(bd.size + clusters.size() * sizeof(ShaderCluster)), alignment);

			bd.size = align(bd.size, uint64_t(sizeof(ShaderClusterBounds)));
			bd.size = align(uint64_t(bd.size + cluster_bounds.size() * sizeof(ShaderClusterBounds)), alignment);

			bd.size = align(uint64_t(bd.size + cluster_lods.size() * sizeof(ShaderClusterLOD)), alignment);
		}

		auto init_callback = [&](void* dest) {
			uint8_t* buffer_data = (uint8_t*)dest;
			uint64_t buffer_offset = 0ull;

			// vertexBuffer - POSITION + WIND:
			switch (position_format)
			{
			case Vertex_POS16::FORMAT:
			{
				vb_pos_wind.offset = buffer_offset;
				vb_pos_wind.size = vertex_positions.size() * sizeof(Vertex_POS16);
				Vertex_POS16* vertices = (Vertex_POS16*)(buffer_data + buffer_offset);
				buffer_offset += align(vb_pos_wind.size, alignment);
				for (size_t i = 0; i < vertex_positions.size(); ++i)
				{
					XMFLOAT3 pos = vertex_positions[i];
					const uint8_t wind = vertex_windweights.empty() ? 0xFF : vertex_windweights[i];
					Vertex_POS16 vert;
					vert.FromFULL(aabb, pos, wind);
					std::memcpy(vertices + i, &vert, sizeof(vert));
				}
			}
			break;
			case Vertex_POS32::FORMAT:
			{
				vb_pos_wind.offset = buffer_offset;
				vb_pos_wind.size = vertex_positions.size() * sizeof(Vertex_POS32);
				Vertex_POS32* vertices = (Vertex_POS32*)(buffer_data + buffer_offset);
				buffer_offset += align(vb_pos_wind.size, alignment);
				for (size_t i = 0; i < vertex_positions.size(); ++i)
				{
					const XMFLOAT3& pos = vertex_positions[i];
					const uint8_t wind = vertex_windweights.empty() ? 0xFF : vertex_windweights[i];
					Vertex_POS32 vert;
					vert.FromFULL(pos);
					std::memcpy(vertices + i, &vert, sizeof(vert));
				}
			}
			break;
			case Vertex_POS32W::FORMAT:
			{
				vb_pos_wind.offset = buffer_offset;
				vb_pos_wind.size = vertex_positions.size() * sizeof(Vertex_POS32W);
				Vertex_POS32W* vertices = (Vertex_POS32W*)(buffer_data + buffer_offset);
				buffer_offset += align(vb_pos_wind.size, alignment);
				for (size_t i = 0; i < vertex_positions.size(); ++i)
				{
					const XMFLOAT3& pos = vertex_positions[i];
					const uint8_t wind = vertex_windweights.empty() ? 0xFF : vertex_windweights[i];
					Vertex_POS32W vert;
					vert.FromFULL(pos, wind);
					std::memcpy(vertices + i, &vert, sizeof(vert));
				}
			}
			break;
			default:
				assert(0);
				break;
			}

			// Create provoking index buffer GPU data:
			if (GetProvokingIndexFormat() == IndexBufferFormat::UINT32)
			{
				ib_provoke.offset = buffer_offset;
				ib_provoke.size = provoke.size() * sizeof(uint32_t);
				uint32_t* indexdata = (uint32_t*)(buffer_data + buffer_offset);
				buffer_offset += align(ib_provoke.size, alignment);
				std::memcpy(indexdata, provoke.data(), ib_provoke.size);
			}
			else
			{
				ib_provoke.offset = buffer_offset;
				ib_provoke.size = provoke.size() * sizeof(uint16_t);
				uint16_t* indexdata = (uint16_t*)(buffer_data + buffer_offset);
				buffer_offset += align(ib_provoke.size, alignment);
				for (size_t i = 0; i < provoke.size(); ++i)
				{
					std::memcpy(indexdata + i, &provoke[i], sizeof(uint16_t));
				}
			}

			// Create reorder index buffer GPU data:
			if (GetIndexFormat() == IndexBufferFormat::UINT32)
			{
				ib_reorder.offset = buffer_offset;
				ib_reorder.size = reorder.size() * sizeof(uint32_t);
				uint32_t* indexdata = (uint32_t*)(buffer_data + buffer_offset);
				buffer_offset += align(ib_reorder.size, alignment);
				std::memcpy(indexdata, reorder.data(), ib_reorder.size);
			}
			else
			{
				ib_reorder.offset = buffer_offset;
				ib_reorder.size = reorder.size() * sizeof(uint16_t);
				uint16_t* indexdata = (uint16_t*)(buffer_data + buffer_offset);
				buffer_offset += align(ib_reorder.size, alignment);
				for (size_t i = 0; i < reorder.size(); ++i)
				{
					std::memcpy(indexdata + i, &reorder[i], sizeof(uint16_t));
				}
			}

			// Create index buffer GPU data:
			if (GetIndexFormat() == IndexBufferFormat::UINT32)
			{
				ib.offset = buffer_offset;
				ib.size = (base_indices.size() + clod_indices.size()) * sizeof(uint32_t);
				uint32_t* indexdata = (uint32_t*)(buffer_data + buffer_offset);
				buffer_offset += align(ib.size, alignment);
				std::memcpy(indexdata, base_indices.data(), base_indices.size() * sizeof(uint32_t));
				if (!clod_indices.empty())
				{
					std::memcpy(indexdata + base_indices.size(), clod_indices.data(), clod_indices.size() * sizeof(uint32_t));
				}
			}
			else
			{
				ib.offset = buffer_offset;
				ib.size = (base_indices.size() + clod_indices.size()) * sizeof(uint16_t);
				uint16_t* indexdata = (uint16_t*)(buffer_data + buffer_offset);
				buffer_offset += align(ib.size, alignment);
				for (size_t i = 0; i < base_indices.size(); ++i)
				{
					std::memcpy(indexdata + i, &base_indices[i], sizeof(uint16_t));
				}
				for (size_t i = 0; i < clod_indices.size(); ++i)
				{
					std::memcpy(indexdata + base_indices.size() + i, &clod_indices[i], sizeof(uint16_t));
				}
			}

			// vertexBuffer - NORMALS:
			if (!vertex_normals.empty())
			{
				vb_nor.offset = buffer_offset;
				vb_nor.size = vertex_normals.size() * sizeof(Vertex_NOR);
				Vertex_NOR* vertices = (Vertex_NOR*)(buffer_data + buffer_offset);
				buffer_offset += align(vb_nor.size, alignment);
				for (size_t i = 0; i < vertex_normals.size(); ++i)
				{
					Vertex_NOR vert;
					vert.FromFULL(vertex_normals[i]);
					std::memcpy(vertices + i, &vert, sizeof(vert));
				}
			}

			// vertexBuffer - TANGENTS
			if (!vertex_tangents.empty())
			{
				vb_tan.offset = buffer_offset;
				vb_tan.size = vertex_tangents.size() * sizeof(Vertex_TAN);
				Vertex_TAN* vertices = (Vertex_TAN*)(buffer_data + buffer_offset);
				buffer_offset += align(vb_tan.size, alignment);
				for (size_t i = 0; i < vertex_tangents.size(); ++i)
				{
					Vertex_TAN vert;
					vert.FromFULL(vertex_tangents[i]);
					std::memcpy(vertices + i, &vert, sizeof(vert));
				}
			}

			// vertexBuffer - UV SETS
			if (!vertex_uvset_0.empty() || !vertex_uvset_1.empty())
			{
				const XMFLOAT2* uv0_stream = vertex_uvset_0.empty() ? vertex_uvset_1.data() : vertex_uvset_0.data();
				const XMFLOAT2* uv1_stream = vertex_uvset_1.empty() ? vertex_uvset_0.data() : vertex_uvset_1.data();

				vb_uvs.offset = buffer_offset;
				vb_uvs.size = uv_count * uv_stride;
				if (uv_stride == sizeof(Vertex_UVS))
				{
					Vertex_UVS* vertices = (Vertex_UVS*)(buffer_data + buffer_offset);
					buffer_offset += align(vb_uvs.size, alignment);
					for (size_t i = 0; i < uv_count; ++i)
					{
						Vertex_UVS vert;
						vert.uv0.FromFULL(uv0_stream[i], uv_range_min, uv_range_max);
						vert.uv1.FromFULL(uv1_stream[i], uv_range_min, uv_range_max);
						std::memcpy(vertices + i, &vert, sizeof(vert));
					}
				}
				else
				{
					Vertex_UVS32* vertices = (Vertex_UVS32*)(buffer_data + buffer_offset);
					buffer_offset += align(vb_uvs.size, alignment);
					for (size_t i = 0; i < uv_count; ++i)
					{
						Vertex_UVS32 vert;
						vert.uv0.FromFULL(uv0_stream[i], uv_range_min, uv_range_max);
						vert.uv1.FromFULL(uv1_stream[i], uv_range_min, uv_range_max);
						std::memcpy(vertices + i, &vert, sizeof(vert));
					}
				}
			}

			// vertexBuffer - ATLAS
			if (!vertex_atlas.empty())
			{
				vb_atl.offset = buffer_offset;
				vb_atl.size = vertex_atlas.size() * sizeof(Vertex_TEX);
				Vertex_TEX* vertices = (Vertex_TEX*)(buffer_data + buffer_offset);
				buffer_offset += align(vb_atl.size, alignment);
				for (size_t i = 0; i < vertex_atlas.size(); ++i)
				{
					Vertex_TEX vert;
					vert.FromFULL(vertex_atlas[i]);
					std::memcpy(vertices + i, &vert, sizeof(vert));
				}
			}

			// vertexBuffer - COLORS
			if (!vertex_colors.empty())
			{
				vb_col.offset = buffer_offset;
				vb_col.size = vertex_colors.size() * sizeof(Vertex_COL);
				Vertex_COL* vertices = (Vertex_COL*)(buffer_data + buffer_offset);
				buffer_offset += align(vb_col.size, alignment);
				for (size_t i = 0; i < vertex_colors.size(); ++i)
				{
					Vertex_COL vert;
					vert.color = vertex_colors[i];
					std::memcpy(vertices + i, &vert, sizeof(vert));
				}
			}

			// bone reference buffers (skinning, soft body):
			if (!vertex_boneindices.empty())
			{
				vb_bon.offset = buffer_offset;
				const size_t influence_div4 = GetBoneInfluenceDiv4();
				vb_bon.size = (vertex_boneindices.size() + vertex_boneindices2.size()) * sizeof(Vertex_BON);
				Vertex_BON* vertices = (Vertex_BON*)(buffer_data + buffer_offset);
				buffer_offset += align(vb_bon.size, alignment);
				assert(vertex_boneindices.size() == vertex_boneweights.size()); // must have same number of indices as weights
				assert(vertex_boneindices2.empty() || vertex_boneindices2.size() == vertex_boneindices.size()); // if second influence stream exists, it must be as large as the first
				assert(vertex_boneindices2.size() == vertex_boneweights2.size()); // must have same number of indices as weights
				for (size_t i = 0; i < vertex_boneindices.size(); ++i)
				{
					// Normalize weights:
					//	Note: if multiple influence streams are present,
					//	we have to normalize them together, not separately
					float weights[8] = {};
					weights[0] = vertex_boneweights[i].x;
					weights[1] = vertex_boneweights[i].y;
					weights[2] = vertex_boneweights[i].z;
					weights[3] = vertex_boneweights[i].w;
					if (influence_div4 > 1)
					{
						weights[4] = vertex_boneweights2[i].x;
						weights[5] = vertex_boneweights2[i].y;
						weights[6] = vertex_boneweights2[i].z;
						weights[7] = vertex_boneweights2[i].w;
					}
					float sum = 0;
					for (auto& weight : weights)
					{
						sum += weight;
					}
					// Only normalize if not already normalized (and non-zero). Otherwise we could slightly
					// change already normalized weights each time due to floating point rounding errors.
					// epsilon = 1e-5 is fine because weights on the GPU are packed into 12 bits, so there
					// the smallest difference is 1/4095 = 2.4e-4, and for CPU skinning 1e-5 is still unnoticeable
					// (a vertex 100m from the origin would be shifted by 1mm at most)
					if (sum > 0 && std::abs(sum - 1) > 1e-5f)
					{
						const float norm = 1.0f / sum;
						for (auto& weight : weights)
						{
							weight *= norm;
						}
					}
					// Store back normalized weights:
					vertex_boneweights[i].x = weights[0];
					vertex_boneweights[i].y = weights[1];
					vertex_boneweights[i].z = weights[2];
					vertex_boneweights[i].w = weights[3];
					if (influence_div4 > 1)
					{
						vertex_boneweights2[i].x = weights[4];
						vertex_boneweights2[i].y = weights[5];
						vertex_boneweights2[i].z = weights[6];
						vertex_boneweights2[i].w = weights[7];
					}

					Vertex_BON vert;
					vert.FromFULL(vertex_boneindices[i], vertex_boneweights[i]);
					std::memcpy(vertices + (i * influence_div4 + 0), &vert, sizeof(vert));

					if (influence_div4 > 1)
					{
						vert.FromFULL(vertex_boneindices2[i], vertex_boneweights2[i]);
						std::memcpy(vertices + (i * influence_div4 + 1), &vert, sizeof(vert));
					}
				}
			}

			// morph buffers:
			if (!morph_targets.empty())
			{
				vb_mor.offset = buffer_offset;
				for (MorphTarget& morph : morph_targets)
				{
					if (!morph.vertex_positions.empty())
					{
						morph.offset_pos = (buffer_offset - vb_mor.offset) / morph_stride;
						XMHALF4* vertices = (XMHALF4*)(buffer_data + buffer_offset);
						std::fill(vertices, vertices + vertex_positions.size(), 0);
						if (morph.sparse_indices_positions.empty())
						{
							// flat morphs:
							for (size_t i = 0; i < morph.vertex_positions.size(); ++i)
							{
								XMStoreHalf4(vertices + i, XMLoadFloat3(&morph.vertex_positions[i]));
							}
						}
						else
						{
							// sparse morphs will be flattened for GPU because they will be evaluated in skinning for every vertex:
							for (size_t i = 0; i < morph.sparse_indices_positions.size(); ++i)
							{
								const uint32_t ind = morph.sparse_indices_positions[i];
								XMStoreHalf4(vertices + ind, XMLoadFloat3(&morph.vertex_positions[i]));
							}
						}
						buffer_offset += align(uint64_t(vertex_positions.size() * sizeof(XMHALF4)), alignment);
					}
					if (!morph.vertex_normals.empty())
					{
						morph.offset_nor = (buffer_offset - vb_mor.offset) / morph_stride;
						XMHALF4* vertices = (XMHALF4*)(buffer_data + buffer_offset);
						std::fill(vertices, vertices + vertex_normals.size(), 0);
						if (morph.sparse_indices_normals.empty())
						{
							// flat morphs:
							for (size_t i = 0; i < morph.vertex_normals.size(); ++i)
							{
								XMStoreHalf4(vertices + i, XMLoadFloat3(&morph.vertex_normals[i]));
							}
						}
						else
						{
							// sparse morphs will be flattened for GPU because they will be evaluated in skinning for every vertex:
							for (size_t i = 0; i < morph.sparse_indices_normals.size(); ++i)
							{
								const uint32_t ind = morph.sparse_indices_normals[i];
								XMStoreHalf4(vertices + ind, XMLoadFloat3(&morph.vertex_normals[i]));
							}
						}
						buffer_offset += align(uint64_t(vertex_normals.size() * sizeof(XMHALF4)), alignment);
					}
				}
				vb_mor.size = buffer_offset - vb_mor.offset;
			}

			if (!clusters.empty())
			{
				buffer_offset = align(buffer_offset, uint64_t(sizeof(ShaderCluster)));
				vb_clu.offset = buffer_offset;
				vb_clu.size = clusters.size() * sizeof(ShaderCluster);
				std::memcpy(buffer_data + buffer_offset, clusters.data(), vb_clu.size);
				buffer_offset += align(vb_clu.size, alignment);
			}
			if (!cluster_bounds.empty())
			{
				buffer_offset = align(buffer_offset, uint64_t(sizeof(ShaderClusterBounds)));
				vb_bou.offset = buffer_offset;
				vb_bou.size = cluster_bounds.size() * sizeof(ShaderClusterBounds);
				std::memcpy(buffer_data + buffer_offset, cluster_bounds.data(), vb_bou.size);
				buffer_offset += align(vb_bou.size, alignment);
			}
			if (!cluster_lods.empty())
			{
				vb_lod.offset = buffer_offset;
				vb_lod.size = cluster_lods.size() * sizeof(ShaderClusterLOD);
				std::memcpy(buffer_data + buffer_offset, cluster_lods.data(), vb_lod.size);
				buffer_offset += align(vb_lod.size, alignment);
			}
		};

		// The suballocation strategy is used to have all mesh buffers reside in a global buffer
		//	With this we can avoid rebinding the index buffer for every mesh and can work with purely offsets
		//	Though the index buffer will still need to be rebound if the index format changes, but that happens less frequently
		wi::renderer::BufferSuballocation suballoc = wi::renderer::SuballocateGPUBuffer(bd.size);
		if (suballoc.IsValid())
		{
			bool success = device->CreateBuffer2(&bd, init_callback, &generalBuffer, &suballoc.alias, suballoc.allocation.byte_offset);
			assert(success);
			device->SetName(&generalBuffer, "MeshComponent::generalBuffer (suballocated)");
			generalBufferOffsetAllocation = std::move(suballoc.allocation);
			generalBufferOffsetAllocationAlias = std::move(suballoc.alias);
		}
		else
		{
			// If suballocation was not successful, a standalone buffer can be created instead:
			bool success = device->CreateBuffer2(&bd, init_callback, &generalBuffer);
			assert(success);
			device->SetName(&generalBuffer, "MeshComponent::generalBuffer");
		}

		const Format ib_format = GetIndexFormat() == IndexBufferFormat::UINT32 ? Format::R32_UINT : Format::R16_UINT;

		assert(ib_reorder.IsValid());
		ib_reorder.subresource_srv = device->CreateSubresource(&generalBuffer, SubresourceType::SRV, ib_reorder.offset, ib_reorder.size, &ib_format);
		ib_reorder.descriptor_srv = device->GetDescriptorIndex(&generalBuffer, SubresourceType::SRV, ib_reorder.subresource_srv);

		assert(ib.IsValid());
		ib.subresource_srv = device->CreateSubresource(&generalBuffer, SubresourceType::SRV, ib.offset, ib.size, &ib_format);
		ib.descriptor_srv = device->GetDescriptorIndex(&generalBuffer, SubresourceType::SRV, ib.subresource_srv);

		assert(vb_pos_wind.IsValid());
		vb_pos_wind.subresource_srv = device->CreateSubresource(&generalBuffer, SubresourceType::SRV, vb_pos_wind.offset, vb_pos_wind.size, &position_format);
		vb_pos_wind.descriptor_srv = device->GetDescriptorIndex(&generalBuffer, SubresourceType::SRV, vb_pos_wind.subresource_srv);

		if (vb_nor.IsValid())
		{
			vb_nor.subresource_srv = device->CreateSubresource(&generalBuffer, SubresourceType::SRV, vb_nor.offset, vb_nor.size, &Vertex_NOR::FORMAT);
			vb_nor.descriptor_srv = device->GetDescriptorIndex(&generalBuffer, SubresourceType::SRV, vb_nor.subresource_srv);
		}
		if (vb_tan.IsValid())
		{
			vb_tan.subresource_srv = device->CreateSubresource(&generalBuffer, SubresourceType::SRV, vb_tan.offset, vb_tan.size, &Vertex_TAN::FORMAT);
			vb_tan.descriptor_srv = device->GetDescriptorIndex(&generalBuffer, SubresourceType::SRV, vb_tan.subresource_srv);
		}
		if (vb_uvs.IsValid())
		{
			vb_uvs.subresource_srv = device->CreateSubresource(&generalBuffer, SubresourceType::SRV, vb_uvs.offset, vb_uvs.size, &uv_format);
			vb_uvs.descriptor_srv = device->GetDescriptorIndex(&generalBuffer, SubresourceType::SRV, vb_uvs.subresource_srv);
		}
		if (vb_atl.IsValid())
		{
			vb_atl.subresource_srv = device->CreateSubresource(&generalBuffer, SubresourceType::SRV, vb_atl.offset, vb_atl.size, &Vertex_TEX::FORMAT);
			vb_atl.descriptor_srv = device->GetDescriptorIndex(&generalBuffer, SubresourceType::SRV, vb_atl.subresource_srv);
		}
		if (vb_col.IsValid())
		{
			vb_col.subresource_srv = device->CreateSubresource(&generalBuffer, SubresourceType::SRV, vb_col.offset, vb_col.size, &Vertex_COL::FORMAT);
			vb_col.descriptor_srv = device->GetDescriptorIndex(&generalBuffer, SubresourceType::SRV, vb_col.subresource_srv);
		}
		if (vb_bon.IsValid())
		{
			vb_bon.subresource_srv = device->CreateSubresource(&generalBuffer, SubresourceType::SRV, vb_bon.offset, vb_bon.size);
			vb_bon.descriptor_srv = device->GetDescriptorIndex(&generalBuffer, SubresourceType::SRV, vb_bon.subresource_srv);
		}
		if (vb_mor.IsValid())
		{
			vb_mor.subresource_srv = device->CreateSubresource(&generalBuffer, SubresourceType::SRV, vb_mor.offset, vb_mor.size, &morph_format);
			vb_mor.descriptor_srv = device->GetDescriptorIndex(&generalBuffer, SubresourceType::SRV, vb_mor.subresource_srv);
		}
		if (vb_clu.IsValid())
		{
			static constexpr uint32_t cluster_stride = sizeof(ShaderCluster);
			vb_clu.subresource_srv = device->CreateSubresource(&generalBuffer, SubresourceType::SRV, vb_clu.offset, vb_clu.size, nullptr, &cluster_stride);
			vb_clu.descriptor_srv = device->GetDescriptorIndex(&generalBuffer, SubresourceType::SRV, vb_clu.subresource_srv);
		}
		if (vb_bou.IsValid())
		{
			static constexpr uint32_t cluster_stride = sizeof(ShaderClusterBounds);
			vb_bou.subresource_srv = device->CreateSubresource(&generalBuffer, SubresourceType::SRV, vb_bou.offset, vb_bou.size, nullptr, &cluster_stride);
			vb_bou.descriptor_srv = device->GetDescriptorIndex(&generalBuffer, SubresourceType::SRV, vb_bou.subresource_srv);
		}
		if (vb_lod.IsValid())
		{
			vb_lod.subresource_srv = device->CreateSubresource(&generalBuffer, SubresourceType::SRV, vb_lod.offset, vb_lod.size);
			vb_lod.descriptor_srv = device->GetDescriptorIndex(&generalBuffer, SubresourceType::SRV, vb_lod.subresource_srv);
		}

		if (!vertex_boneindices.empty() || !morph_targets.empty() || IsDeformable())
		{
			CreateStreamoutRenderData();
		}
	}
	void MeshComponent::CreateStreamoutRenderData()
	{
		GraphicsDevice* device = wi::graphics::GetDevice();

		GPUBufferDesc desc;
		desc.usage = Usage::DEFAULT;
		desc.bind_flags = BindFlag::VERTEX_BUFFER | BindFlag::SHADER_RESOURCE | BindFlag::UNORDERED_ACCESS;
		desc.misc_flags = ResourceMiscFlag::BUFFER_RAW | ResourceMiscFlag::TYPED_FORMAT_CASTING | ResourceMiscFlag::NO_DEFAULT_DESCRIPTORS;
		if (device->CheckCapability(GraphicsDeviceCapability::RAYTRACING))
		{
			desc.misc_flags |= ResourceMiscFlag::RAY_TRACING;
		}

		const uint64_t alignment = device->GetMinOffsetAlignment(&desc) * sizeof(Vertex_POS32); // additional alignment for RGB32F
		desc.size =
			align(uint64_t(vertex_positions.size() * sizeof(Vertex_POS32W)), alignment) + // pos
			align(uint64_t(vertex_positions.size() * sizeof(Vertex_POS32W)), alignment) + // prevpos
			align(uint64_t(vertex_normals.size() * sizeof(Vertex_NOR)), alignment) +
			align(uint64_t(vertex_tangents.size() * sizeof(Vertex_TAN)), alignment)
			;

		bool success = device->CreateBuffer(&desc, nullptr, &streamoutBuffer);
		assert(success);
		device->SetName(&streamoutBuffer, "MeshComponent::streamoutBuffer");

		uint64_t buffer_offset = 0ull;

		so_pos.offset = buffer_offset;
		so_pos.size = vertex_positions.size() * sizeof(Vertex_POS32W);
		buffer_offset += align(so_pos.size, alignment);
		so_pos.subresource_srv = device->CreateSubresource(&streamoutBuffer, SubresourceType::SRV, so_pos.offset, so_pos.size, &Vertex_POS32W::FORMAT);
		so_pos.subresource_uav = device->CreateSubresource(&streamoutBuffer, SubresourceType::UAV, so_pos.offset, so_pos.size, &Vertex_POS32W::FORMAT); // UAV can't have RGB32_F format!
		so_pos.descriptor_srv = device->GetDescriptorIndex(&streamoutBuffer, SubresourceType::SRV, so_pos.subresource_srv);
		so_pos.descriptor_uav = device->GetDescriptorIndex(&streamoutBuffer, SubresourceType::UAV, so_pos.subresource_uav);

		so_pre.offset = buffer_offset;
		so_pre.size = so_pos.size;
		buffer_offset += align(so_pre.size, alignment);
		so_pre.subresource_srv = device->CreateSubresource(&streamoutBuffer, SubresourceType::SRV, so_pre.offset, so_pre.size, &Vertex_POS32W::FORMAT);
		so_pre.subresource_uav = device->CreateSubresource(&streamoutBuffer, SubresourceType::UAV, so_pre.offset, so_pre.size, &Vertex_POS32W::FORMAT); // UAV can't have RGB32_F format!
		so_pre.descriptor_srv = device->GetDescriptorIndex(&streamoutBuffer, SubresourceType::SRV, so_pre.subresource_srv);
		so_pre.descriptor_uav = device->GetDescriptorIndex(&streamoutBuffer, SubresourceType::UAV, so_pre.subresource_uav);

		if (vb_nor.IsValid())
		{
			so_nor.offset = buffer_offset;
			so_nor.size = vb_nor.size;
			buffer_offset += align(so_nor.size, alignment);
			so_nor.subresource_srv = device->CreateSubresource(&streamoutBuffer, SubresourceType::SRV, so_nor.offset, so_nor.size, &Vertex_NOR::FORMAT);
			so_nor.subresource_uav = device->CreateSubresource(&streamoutBuffer, SubresourceType::UAV, so_nor.offset, so_nor.size, &Vertex_NOR::FORMAT);
			so_nor.descriptor_srv = device->GetDescriptorIndex(&streamoutBuffer, SubresourceType::SRV, so_nor.subresource_srv);
			so_nor.descriptor_uav = device->GetDescriptorIndex(&streamoutBuffer, SubresourceType::UAV, so_nor.subresource_uav);
		}

		if (vb_tan.IsValid())
		{
			so_tan.offset = buffer_offset;
			so_tan.size = vb_tan.size;
			buffer_offset += align(so_tan.size, alignment);
			so_tan.subresource_srv = device->CreateSubresource(&streamoutBuffer, SubresourceType::SRV, so_tan.offset, so_tan.size, &Vertex_TAN::FORMAT);
			so_tan.subresource_uav = device->CreateSubresource(&streamoutBuffer, SubresourceType::UAV, so_tan.offset, so_tan.size, &Vertex_TAN::FORMAT);
			so_tan.descriptor_srv = device->GetDescriptorIndex(&streamoutBuffer, SubresourceType::SRV, so_tan.subresource_srv);
			so_tan.descriptor_uav = device->GetDescriptorIndex(&streamoutBuffer, SubresourceType::UAV, so_tan.subresource_uav);
		}

		ResetDeform();
	}
	void MeshComponent::CreateRaytracingRenderData()
	{
		GraphicsDevice* device = wi::graphics::GetDevice();

		if (!device->CheckCapability(GraphicsDeviceCapability::RAYTRACING))
			return;

		BLAS_state = MeshComponent::BLAS_STATE_NEEDS_REBUILD;

		const uint32_t lod_count = GetLODCount();
		BLASes.resize(lod_count);
		for (uint32_t lod = 0; lod < lod_count; ++lod)
		{
			RaytracingAccelerationStructureDesc desc;
			desc.type = RaytracingAccelerationStructureDesc::Type::BOTTOMLEVEL;

			if (streamoutBuffer.IsValid())
			{
				desc.flags |= RaytracingAccelerationStructureDesc::FLAG_ALLOW_UPDATE;
				desc.flags |= RaytracingAccelerationStructureDesc::FLAG_PREFER_FAST_BUILD;
			}
			else
			{
				desc.flags |= RaytracingAccelerationStructureDesc::FLAG_PREFER_FAST_TRACE;
			}

			uint32_t first_subset = 0;
			uint32_t last_subset = 0;
			GetLODSubsetRange(lod, first_subset, last_subset);
			for (uint32_t subsetIndex = first_subset; subsetIndex < last_subset; ++subsetIndex)
			{
				const MeshComponent::MeshSubset& subset = subsets[subsetIndex];
				desc.bottom_level.geometries.emplace_back();
				auto& geometry = desc.bottom_level.geometries.back();
				geometry.type = RaytracingAccelerationStructureDesc::BottomLevel::Geometry::Type::TRIANGLES;
				geometry.triangles.vertex_buffer = generalBuffer;
				geometry.triangles.vertex_byte_offset = vb_pos_wind.offset;
				geometry.triangles.index_buffer = generalBuffer;
				geometry.triangles.index_format = GetIndexFormat();
				geometry.triangles.index_count = subset.indexCount;
				geometry.triangles.index_offset = ib.offset / GetIndexStride() + subset.indexOffset;
				geometry.triangles.vertex_count = (uint32_t)vertex_positions.size();
				if (so_pos.IsValid())
				{
					geometry.triangles.vertex_format = Format::R32G32B32_FLOAT;
					geometry.triangles.vertex_stride = sizeof(Vertex_POS32W);
				}
				else
				{
					geometry.triangles.vertex_format = position_format == Format::R32G32B32A32_FLOAT ? Format::R32G32B32_FLOAT : position_format;
					geometry.triangles.vertex_stride = GetFormatStride(position_format);
				}
			}

			bool success = device->CreateRaytracingAccelerationStructure(&desc, &BLASes[lod]);
			assert(success);
			device->SetName(&BLASes[lod], std::string("MeshComponent::BLAS[LOD" + std::to_string(lod) + "]").c_str());
		}
	}
	void MeshComponent::ResetDeform()
	{
		if (IsDeformable() && !vertex_positions.empty())
		{
			GPUBufferDesc deform_desc;
			deform_desc.usage = Usage::DEFAULT;
			deform_desc.bind_flags = BindFlag::SHADER_RESOURCE | BindFlag::UNORDERED_ACCESS;
			deform_desc.misc_flags = ResourceMiscFlag::BUFFER_RAW;
			deform_desc.size = vertex_positions.size() * 4 * sizeof(uint32_t);
			GraphicsDevice* device = wi::graphics::GetDevice();
			bool success = device->CreateBufferZeroed(&deform_desc, &deformBuffer);
			assert(success);
			device->SetName(&deformBuffer, "MeshComponent::deformBuffer");
		}
	}
	void MeshComponent::BuildBVH()
	{
		bvh_leaf_aabbs.clear();
		uint32_t first_subset = 0;
		uint32_t last_subset = 0;
		GetLODSubsetRange(0, first_subset, last_subset);
		for (uint32_t subsetIndex = first_subset; subsetIndex < last_subset; ++subsetIndex)
		{
			const MeshComponent::MeshSubset& subset = subsets[subsetIndex];
			if (subset.indexCount == 0)
				continue;
			const uint32_t indexOffset = subset.indexOffset;
			const uint32_t triangleCount = subset.indexCount / 3;
			for (uint32_t triangleIndex = 0; triangleIndex < triangleCount; ++triangleIndex)
			{
				const uint32_t i0 = indices[indexOffset + triangleIndex * 3 + 0];
				const uint32_t i1 = indices[indexOffset + triangleIndex * 3 + 1];
				const uint32_t i2 = indices[indexOffset + triangleIndex * 3 + 2];
				const XMFLOAT3& p0 = vertex_positions[i0];
				const XMFLOAT3& p1 = vertex_positions[i1];
				const XMFLOAT3& p2 = vertex_positions[i2];
				AABB aabb = wi::primitive::AABB(wi::math::Min(p0, wi::math::Min(p1, p2)), wi::math::Max(p0, wi::math::Max(p1, p2)));
				aabb.layerMask = triangleIndex;
				aabb.userdata = subsetIndex;
				bvh_leaf_aabbs.push_back(aabb);
			}
		}
		bvh.Build(bvh_leaf_aabbs.data(), (uint32_t)bvh_leaf_aabbs.size());
	}
	void MeshComponent::ComputeNormals(COMPUTE_NORMALS compute)
	{
		// Start recalculating normals:

		if (compute == COMPUTE_NORMALS_HARD)
		{
			// Compute hard surface normals:

			wi::vector<uint32_t> newIndexBuffer;
			wi::vector<XMFLOAT3> newPositionsBuffer;
			wi::vector<XMFLOAT3> newNormalsBuffer;
			wi::vector<XMFLOAT2> newUV0Buffer;
			wi::vector<XMFLOAT2> newUV1Buffer;
			wi::vector<XMFLOAT2> newAtlasBuffer;
			wi::vector<XMUINT4> newBoneIndicesBuffer;
			wi::vector<XMFLOAT4> newBoneWeightsBuffer;
			wi::vector<uint32_t> newColorsBuffer;
			wi::vector<uint8_t> newWindWeightsBuffer;

			newIndexBuffer.reserve(indices.size());
			newPositionsBuffer.reserve(indices.size());
			newNormalsBuffer.reserve(indices.size());
			if (!vertex_uvset_0.empty()) newUV0Buffer.reserve(indices.size());
			if (!vertex_uvset_1.empty()) newUV1Buffer.reserve(indices.size());
			if (!vertex_atlas.empty()) newAtlasBuffer.reserve(indices.size());
			if (!vertex_boneindices.empty()) newBoneIndicesBuffer.reserve(indices.size());
			if (!vertex_boneweights.empty()) newBoneWeightsBuffer.reserve(indices.size());
			if (!vertex_colors.empty()) newColorsBuffer.reserve(indices.size());
			if (!vertex_windweights.empty()) newWindWeightsBuffer.reserve(indices.size());

			for (size_t face = 0; face < indices.size() / 3; face++)
			{
				uint32_t i0 = indices[face * 3 + 0];
				uint32_t i1 = indices[face * 3 + 1];
				uint32_t i2 = indices[face * 3 + 2];

				XMFLOAT3& p0 = vertex_positions[i0];
				XMFLOAT3& p1 = vertex_positions[i1];
				XMFLOAT3& p2 = vertex_positions[i2];

				XMVECTOR U = XMLoadFloat3(&p2) - XMLoadFloat3(&p0);
				XMVECTOR V = XMLoadFloat3(&p1) - XMLoadFloat3(&p0);

				XMVECTOR N = XMVector3Cross(U, V);
				N = XMVector3Normalize(N);

				XMFLOAT3 normal;
				XMStoreFloat3(&normal, N);

				newPositionsBuffer.push_back(p0);
				newPositionsBuffer.push_back(p1);
				newPositionsBuffer.push_back(p2);

				newNormalsBuffer.push_back(normal);
				newNormalsBuffer.push_back(normal);
				newNormalsBuffer.push_back(normal);

				if (!vertex_uvset_0.empty())
				{
					newUV0Buffer.push_back(vertex_uvset_0[i0]);
					newUV0Buffer.push_back(vertex_uvset_0[i1]);
					newUV0Buffer.push_back(vertex_uvset_0[i2]);
				}

				if (!vertex_uvset_1.empty())
				{
					newUV1Buffer.push_back(vertex_uvset_1[i0]);
					newUV1Buffer.push_back(vertex_uvset_1[i1]);
					newUV1Buffer.push_back(vertex_uvset_1[i2]);
				}

				if (!vertex_atlas.empty())
				{
					newAtlasBuffer.push_back(vertex_atlas[i0]);
					newAtlasBuffer.push_back(vertex_atlas[i1]);
					newAtlasBuffer.push_back(vertex_atlas[i2]);
				}

				if (!vertex_boneindices.empty())
				{
					newBoneIndicesBuffer.push_back(vertex_boneindices[i0]);
					newBoneIndicesBuffer.push_back(vertex_boneindices[i1]);
					newBoneIndicesBuffer.push_back(vertex_boneindices[i2]);
				}

				if (!vertex_boneweights.empty())
				{
					newBoneWeightsBuffer.push_back(vertex_boneweights[i0]);
					newBoneWeightsBuffer.push_back(vertex_boneweights[i1]);
					newBoneWeightsBuffer.push_back(vertex_boneweights[i2]);
				}

				if (!vertex_colors.empty())
				{
					newColorsBuffer.push_back(vertex_colors[i0]);
					newColorsBuffer.push_back(vertex_colors[i1]);
					newColorsBuffer.push_back(vertex_colors[i2]);
				}

				if (!vertex_windweights.empty())
				{
					newWindWeightsBuffer.push_back(vertex_windweights[i0]);
					newWindWeightsBuffer.push_back(vertex_windweights[i1]);
					newWindWeightsBuffer.push_back(vertex_windweights[i2]);
				}

				newIndexBuffer.push_back(static_cast<uint32_t>(newIndexBuffer.size()));
				newIndexBuffer.push_back(static_cast<uint32_t>(newIndexBuffer.size()));
				newIndexBuffer.push_back(static_cast<uint32_t>(newIndexBuffer.size()));
			}

			// For hard surface normals, we created a new mesh in the previous loop through faces, so swap data:
			vertex_positions = std::move(newPositionsBuffer);
			vertex_normals = std::move(newNormalsBuffer);
			vertex_uvset_0 = std::move(newUV0Buffer);
			vertex_uvset_1 = std::move(newUV1Buffer);
			vertex_atlas = std::move(newAtlasBuffer);
			vertex_colors = std::move(newColorsBuffer);
			vertex_windweights = std::move(newWindWeightsBuffer);
			if (!vertex_boneindices.empty())
			{
				vertex_boneindices = std::move(newBoneIndicesBuffer);
			}
			if (!vertex_boneweights.empty())
			{
				vertex_boneweights = std::move(newBoneWeightsBuffer);
			}
			indices = std::move(newIndexBuffer);
		}

		switch (compute)
		{
		case MeshComponent::COMPUTE_NORMALS_HARD:
			break;

		case MeshComponent::COMPUTE_NORMALS_SMOOTH:
		{
			// Compute smooth surface normals:
			if (vertex_positions.empty() || indices.size() < 3)
				break;

			const size_t old_vertex_count = vertex_positions.size();
			auto quantize_f = [](float v) -> int64_t {
				return (int64_t)std::llround(double(v) * 100000.0);
			};

			// 1.) Group vertices by POSITION and accumulate face normals:
			struct PosKey
			{
				int64_t x, y, z;
				bool operator==(const PosKey& o) const { return x == o.x && y == o.y && z == o.z; }
			};
			struct PosKeyHash
			{
				size_t operator()(const PosKey& k) const
				{
					size_t h = 0;
					wi::helper::hash_combine(h, k.x);
					wi::helper::hash_combine(h, k.y);
					wi::helper::hash_combine(h, k.z);
					return h;
				}
			};

			wi::vector<uint32_t> pos_id(old_vertex_count);
			wi::unordered_map<PosKey, uint32_t, PosKeyHash> pos_map;
			pos_map.reserve(old_vertex_count);
			uint32_t unique_pos_count = 0;

			for (size_t i = 0; i < old_vertex_count; ++i)
			{
				const XMFLOAT3& p = vertex_positions[i];
				PosKey key = { quantize_f(p.x), quantize_f(p.y), quantize_f(p.z) };
				auto it = pos_map.find(key);
				if (it != pos_map.end())
				{
					pos_id[i] = it->second;
				}
				else
				{
					pos_map[key] = unique_pos_count;
					pos_id[i] = unique_pos_count++;
				}
			}

			wi::vector<XMFLOAT3> accum_normals(unique_pos_count, XMFLOAT3(0, 0, 0));
			for (size_t face = 0; face < indices.size() / 3; ++face)
			{
				uint32_t i0 = indices[face * 3 + 0];
				uint32_t i1 = indices[face * 3 + 1];
				uint32_t i2 = indices[face * 3 + 2];

				XMVECTOR U = XMLoadFloat3(&vertex_positions[i2]) - XMLoadFloat3(&vertex_positions[i0]);
				XMVECTOR V = XMLoadFloat3(&vertex_positions[i1]) - XMLoadFloat3(&vertex_positions[i0]);
				XMVECTOR N = XMVector3Normalize(XMVector3Cross(U, V));

				XMFLOAT3 normal;
				XMStoreFloat3(&normal, N);

				uint32_t p0 = pos_id[i0];
				uint32_t p1 = pos_id[i1];
				uint32_t p2 = pos_id[i2];

				accum_normals[p0].x += normal.x; accum_normals[p0].y += normal.y; accum_normals[p0].z += normal.z;
				accum_normals[p1].x += normal.x; accum_normals[p1].y += normal.y; accum_normals[p1].z += normal.z;
				accum_normals[p2].x += normal.x; accum_normals[p2].y += normal.y; accum_normals[p2].z += normal.z;
			}

			vertex_normals.resize(old_vertex_count);
			for (size_t i = 0; i < old_vertex_count; ++i)
			{
				vertex_normals[i] = accum_normals[pos_id[i]];
			}

			// 2.) Deduplicate vertices by (POSITION, UV0, UV1, ATLAS, COLOR, SUBSET):
			const bool has_uv0 = vertex_uvset_0.size() == old_vertex_count;
			const bool has_uv1 = vertex_uvset_1.size() == old_vertex_count;
			const bool has_atlas = vertex_atlas.size() == old_vertex_count;
			const bool has_colors = vertex_colors.size() == old_vertex_count;
			const bool has_wind = vertex_windweights.size() == old_vertex_count;
			const bool has_bones = vertex_boneindices.size() == old_vertex_count && vertex_boneweights.size() == old_vertex_count;
			const bool has_bones2 = vertex_boneindices2.size() == old_vertex_count && vertex_boneweights2.size() == old_vertex_count;

			struct VertKey
			{
				uint32_t subset;
				uint32_t pid;
				int64_t u0x, u0y;
				int64_t u1x, u1y;
				int64_t ax, ay;
				uint32_t color;
				bool operator==(const VertKey& o) const
				{
					return subset == o.subset && pid == o.pid &&
						u0x == o.u0x && u0y == o.u0y &&
						u1x == o.u1x && u1y == o.u1y &&
						ax == o.ax && ay == o.ay &&
						color == o.color;
				}
			};
			struct VertKeyHash
			{
				size_t operator()(const VertKey& k) const
				{
					size_t h = 0;
					wi::helper::hash_combine(h, k.subset);
					wi::helper::hash_combine(h, k.pid);
					wi::helper::hash_combine(h, k.u0x);
					wi::helper::hash_combine(h, k.u0y);
					wi::helper::hash_combine(h, k.u1x);
					wi::helper::hash_combine(h, k.u1y);
					wi::helper::hash_combine(h, k.ax);
					wi::helper::hash_combine(h, k.ay);
					wi::helper::hash_combine(h, k.color);
					return h;
				}
			};

			wi::vector<XMFLOAT3> new_positions;
			wi::vector<XMFLOAT3> new_normals;
			wi::vector<XMFLOAT2> new_uv0;
			wi::vector<XMFLOAT2> new_uv1;
			wi::vector<XMFLOAT2> new_atlas;
			wi::vector<uint32_t> new_colors;
			wi::vector<uint8_t> new_wind;
			wi::vector<XMUINT4> new_boneindices;
			wi::vector<XMFLOAT4> new_boneweights;
			wi::vector<XMUINT4> new_boneindices2;
			wi::vector<XMFLOAT4> new_boneweights2;

			new_positions.reserve(old_vertex_count);
			new_normals.reserve(old_vertex_count);
			if (has_uv0) new_uv0.reserve(old_vertex_count);
			if (has_uv1) new_uv1.reserve(old_vertex_count);
			if (has_atlas) new_atlas.reserve(old_vertex_count);
			if (has_colors) new_colors.reserve(old_vertex_count);
			if (has_wind) new_wind.reserve(old_vertex_count);
			if (has_bones) { new_boneindices.reserve(old_vertex_count); new_boneweights.reserve(old_vertex_count); }
			if (has_bones2) { new_boneindices2.reserve(old_vertex_count); new_boneweights2.reserve(old_vertex_count); }

			wi::unordered_map<VertKey, uint32_t, VertKeyHash> vert_map;
			vert_map.reserve(old_vertex_count);

			auto remap_index = [&](uint32_t subsetIndex, uint32_t oldIdx) -> uint32_t {
				VertKey key = {};
				key.subset = subsetIndex;
				key.pid = pos_id[oldIdx];
				if (has_uv0) { key.u0x = quantize_f(vertex_uvset_0[oldIdx].x); key.u0y = quantize_f(vertex_uvset_0[oldIdx].y); }
				if (has_uv1) { key.u1x = quantize_f(vertex_uvset_1[oldIdx].x); key.u1y = quantize_f(vertex_uvset_1[oldIdx].y); }
				if (has_atlas) { key.ax = quantize_f(vertex_atlas[oldIdx].x); key.ay = quantize_f(vertex_atlas[oldIdx].y); }
				if (has_colors) { key.color = vertex_colors[oldIdx]; }

				auto it = vert_map.find(key);
				if (it != vert_map.end())
					return it->second;

				uint32_t newIdx = (uint32_t)new_positions.size();
				vert_map[key] = newIdx;
				new_positions.push_back(vertex_positions[oldIdx]);
				new_normals.push_back(vertex_normals[oldIdx]);
				if (has_uv0) new_uv0.push_back(vertex_uvset_0[oldIdx]);
				if (has_uv1) new_uv1.push_back(vertex_uvset_1[oldIdx]);
				if (has_atlas) new_atlas.push_back(vertex_atlas[oldIdx]);
				if (has_colors) new_colors.push_back(vertex_colors[oldIdx]);
				if (has_wind) new_wind.push_back(vertex_windweights[oldIdx]);
				if (has_bones) { new_boneindices.push_back(vertex_boneindices[oldIdx]); new_boneweights.push_back(vertex_boneweights[oldIdx]); }
				if (has_bones2) { new_boneindices2.push_back(vertex_boneindices2[oldIdx]); new_boneweights2.push_back(vertex_boneweights2[oldIdx]); }
				return newIdx;
			};

			if (subsets.empty())
			{
				for (uint32_t& idx : indices)
				{
					idx = remap_index(0, idx);
				}
			}
			else
			{
				for (uint32_t subsetIndex = 0; subsetIndex < (uint32_t)subsets.size(); ++subsetIndex)
				{
					const MeshComponent::MeshSubset& subset = subsets[subsetIndex];
					uint32_t end = std::min((uint32_t)indices.size(), subset.indexOffset + subset.indexCount);
					for (uint32_t i = subset.indexOffset; i < end; ++i)
					{
						indices[i] = remap_index(subsetIndex, indices[i]);
					}
				}
			}

			vertex_positions = std::move(new_positions);
			vertex_normals = std::move(new_normals);
			if (has_uv0) vertex_uvset_0 = std::move(new_uv0);
			if (has_uv1) vertex_uvset_1 = std::move(new_uv1);
			if (has_atlas) vertex_atlas = std::move(new_atlas);
			if (has_colors) vertex_colors = std::move(new_colors);
			if (has_wind) vertex_windweights = std::move(new_wind);
			if (has_bones) { vertex_boneindices = std::move(new_boneindices); vertex_boneweights = std::move(new_boneweights); }
			if (has_bones2) { vertex_boneindices2 = std::move(new_boneindices2); vertex_boneweights2 = std::move(new_boneweights2); }
		}
		break;

		case MeshComponent::COMPUTE_NORMALS_SMOOTH_FAST:
		{
			vertex_normals.resize(vertex_positions.size());
			for (size_t i = 0; i < vertex_normals.size(); i++)
			{
				vertex_normals[i] = XMFLOAT3(0, 0, 0);
			}
			uint32_t first_subset = 0;
			uint32_t last_subset = 0;
			GetLODSubsetRange(0, first_subset, last_subset);
			for (uint32_t subsetIndex = first_subset; subsetIndex < last_subset; ++subsetIndex)
			{
				const MeshSubset& subset = subsets[subsetIndex];

				for (uint32_t i = 0; i < subset.indexCount / 3; ++i)
				{
					uint32_t index1 = indices[subset.indexOffset + i * 3 + 0];
					uint32_t index2 = indices[subset.indexOffset + i * 3 + 1];
					uint32_t index3 = indices[subset.indexOffset + i * 3 + 2];

					XMVECTOR side1 = XMLoadFloat3(&vertex_positions[index1]) - XMLoadFloat3(&vertex_positions[index3]);
					XMVECTOR side2 = XMLoadFloat3(&vertex_positions[index1]) - XMLoadFloat3(&vertex_positions[index2]);
					XMVECTOR N = XMVector3Normalize(XMVector3Cross(side1, side2));
					XMFLOAT3 normal;
					XMStoreFloat3(&normal, N);

					vertex_normals[index1].x += normal.x;
					vertex_normals[index1].y += normal.y;
					vertex_normals[index1].z += normal.z;

					vertex_normals[index2].x += normal.x;
					vertex_normals[index2].y += normal.y;
					vertex_normals[index2].z += normal.z;

					vertex_normals[index3].x += normal.x;
					vertex_normals[index3].y += normal.y;
					vertex_normals[index3].z += normal.z;
				}
			}
		}
		break;

		}

		vertex_tangents.clear(); // <- will be recomputed

		CreateRenderData(); // <- normals will be normalized here!
	}
	void MeshComponent::FlipCulling()
	{
		for (size_t face = 0; face < indices.size() / 3; face++)
		{
			uint32_t i0 = indices[face * 3 + 0];
			uint32_t i1 = indices[face * 3 + 1];
			uint32_t i2 = indices[face * 3 + 2];

			indices[face * 3 + 0] = i0;
			indices[face * 3 + 1] = i2;
			indices[face * 3 + 2] = i1;
		}

		CreateRenderData();
	}
	void MeshComponent::FlipNormals()
	{
		for (auto& normal : vertex_normals)
		{
			normal.x *= -1;
			normal.y *= -1;
			normal.z *= -1;
		}

		CreateRenderData();
	}
	void MeshComponent::Subdivide()
	{
		if (indices.size() < 3 || vertex_positions.empty())
			return;

		const size_t old_vertex_count = vertex_positions.size();
		const bool has_normals = vertex_normals.size() == old_vertex_count;
		const bool has_tangents = vertex_tangents.size() == old_vertex_count;
		const bool has_uv0 = vertex_uvset_0.size() == old_vertex_count;
		const bool has_uv1 = vertex_uvset_1.size() == old_vertex_count;
		const bool has_atlas = vertex_atlas.size() == old_vertex_count;
		const bool has_colors = vertex_colors.size() == old_vertex_count;
		const bool has_wind = vertex_windweights.size() == old_vertex_count;
		const bool has_bones = vertex_boneindices.size() == old_vertex_count && vertex_boneweights.size() == old_vertex_count;
		const bool has_bones2 = vertex_boneindices2.size() == old_vertex_count && vertex_boneweights2.size() == old_vertex_count;

		wi::unordered_map<uint64_t, uint32_t> edge_midpoints;
		edge_midpoints.reserve(indices.size());

		auto get_midpoint = [&](uint32_t a, uint32_t b) -> uint32_t {
			uint32_t lo = std::min(a, b);
			uint32_t hi = std::max(a, b);
			uint64_t key = (uint64_t(lo) << 32ull) | uint64_t(hi);
			auto it = edge_midpoints.find(key);
			if (it != edge_midpoints.end())
				return it->second;

			uint32_t mid = (uint32_t)vertex_positions.size();
			edge_midpoints[key] = mid;

			const XMFLOAT3& pa = vertex_positions[a];
			const XMFLOAT3& pb = vertex_positions[b];
			vertex_positions.push_back(XMFLOAT3(
				(pa.x + pb.x) * 0.5f,
				(pa.y + pb.y) * 0.5f,
				(pa.z + pb.z) * 0.5f
			));

			if (has_normals)
			{
				XMVECTOR N = XMVector3Normalize(XMLoadFloat3(&vertex_normals[a]) + XMLoadFloat3(&vertex_normals[b]));
				XMFLOAT3 n;
				XMStoreFloat3(&n, N);
				vertex_normals.push_back(n);
			}
			if (has_tangents)
			{
				XMVECTOR T = XMVector3Normalize(XMLoadFloat4(&vertex_tangents[a]) + XMLoadFloat4(&vertex_tangents[b]));
				XMFLOAT4 t;
				XMStoreFloat4(&t, T);
				t.w = vertex_tangents[a].w;
				vertex_tangents.push_back(t);
			}
			if (has_uv0)
			{
				const XMFLOAT2& uva = vertex_uvset_0[a];
				const XMFLOAT2& uvb = vertex_uvset_0[b];
				vertex_uvset_0.push_back(XMFLOAT2((uva.x + uvb.x) * 0.5f, (uva.y + uvb.y) * 0.5f));
			}
			if (has_uv1)
			{
				const XMFLOAT2& uva = vertex_uvset_1[a];
				const XMFLOAT2& uvb = vertex_uvset_1[b];
				vertex_uvset_1.push_back(XMFLOAT2((uva.x + uvb.x) * 0.5f, (uva.y + uvb.y) * 0.5f));
			}
			if (has_atlas)
			{
				const XMFLOAT2& uva = vertex_atlas[a];
				const XMFLOAT2& uvb = vertex_atlas[b];
				vertex_atlas.push_back(XMFLOAT2((uva.x + uvb.x) * 0.5f, (uva.y + uvb.y) * 0.5f));
			}
			if (has_colors)
			{
				wi::Color ca(vertex_colors[a]);
				wi::Color cb(vertex_colors[b]);
				wi::Color cm(
					uint8_t((uint32_t(ca.getR()) + uint32_t(cb.getR())) / 2),
					uint8_t((uint32_t(ca.getG()) + uint32_t(cb.getG())) / 2),
					uint8_t((uint32_t(ca.getB()) + uint32_t(cb.getB())) / 2),
					uint8_t((uint32_t(ca.getA()) + uint32_t(cb.getA())) / 2)
				);
				vertex_colors.push_back(cm.rgba);
			}
			if (has_wind)
			{
				vertex_windweights.push_back(uint8_t((uint32_t(vertex_windweights[a]) + uint32_t(vertex_windweights[b])) / 2));
			}
			if (has_bones)
			{
				vertex_boneindices.push_back(vertex_boneindices[a]);
				vertex_boneweights.push_back(vertex_boneweights[a]);
			}
			if (has_bones2)
			{
				vertex_boneindices2.push_back(vertex_boneindices2[a]);
				vertex_boneweights2.push_back(vertex_boneweights2[a]);
			}
			for (MorphTarget& morph : morph_targets)
			{
				if (morph.sparse_indices_positions.empty() && morph.vertex_positions.size() == mid)
				{
					const XMFLOAT3& ma = morph.vertex_positions[a];
					const XMFLOAT3& mb = morph.vertex_positions[b];
					morph.vertex_positions.push_back(XMFLOAT3((ma.x + mb.x) * 0.5f, (ma.y + mb.y) * 0.5f, (ma.z + mb.z) * 0.5f));
				}
				if (morph.sparse_indices_normals.empty() && morph.vertex_normals.size() == mid)
				{
					const XMFLOAT3& ma = morph.vertex_normals[a];
					const XMFLOAT3& mb = morph.vertex_normals[b];
					morph.vertex_normals.push_back(XMFLOAT3((ma.x + mb.x) * 0.5f, (ma.y + mb.y) * 0.5f, (ma.z + mb.z) * 0.5f));
				}
			}

			return mid;
		};

		wi::vector<uint32_t> new_indices;
		new_indices.reserve(indices.size() * 4);

		if (subsets.empty())
		{
			for (size_t i = 0; i + 2 < indices.size(); i += 3)
			{
				uint32_t i0 = indices[i + 0];
				uint32_t i1 = indices[i + 1];
				uint32_t i2 = indices[i + 2];
				uint32_t m01 = get_midpoint(i0, i1);
				uint32_t m12 = get_midpoint(i1, i2);
				uint32_t m20 = get_midpoint(i2, i0);

				new_indices.push_back(i0);  new_indices.push_back(m01); new_indices.push_back(m20);
				new_indices.push_back(m01); new_indices.push_back(i1);  new_indices.push_back(m12);
				new_indices.push_back(m20); new_indices.push_back(m12); new_indices.push_back(i2);
				new_indices.push_back(m01); new_indices.push_back(m12); new_indices.push_back(m20);
			}
		}
		else
		{
			for (MeshSubset& subset : subsets)
			{
				uint32_t new_offset = (uint32_t)new_indices.size();
				uint32_t end = std::min((uint32_t)indices.size(), subset.indexOffset + subset.indexCount);
				for (uint32_t i = subset.indexOffset; i + 2 < end; i += 3)
				{
					uint32_t i0 = indices[i + 0];
					uint32_t i1 = indices[i + 1];
					uint32_t i2 = indices[i + 2];
					uint32_t m01 = get_midpoint(i0, i1);
					uint32_t m12 = get_midpoint(i1, i2);
					uint32_t m20 = get_midpoint(i2, i0);

					new_indices.push_back(i0);  new_indices.push_back(m01); new_indices.push_back(m20);
					new_indices.push_back(m01); new_indices.push_back(i1);  new_indices.push_back(m12);
					new_indices.push_back(m20); new_indices.push_back(m12); new_indices.push_back(i2);
					new_indices.push_back(m01); new_indices.push_back(m12); new_indices.push_back(m20);
				}
				subset.indexOffset = new_offset;
				subset.indexCount = (uint32_t)new_indices.size() - new_offset;
			}
		}

		indices = std::move(new_indices);

		const bool had_blas = !BLASes.empty();
		CreateRenderData();
		if (had_blas)
		{
			CreateRaytracingRenderData();
		}
		if (IsBVHEnabled())
		{
			BuildBVH();
		}
	}
	void MeshComponent::Recenter()
	{
		const XMFLOAT3 center = aabb.getCenter();

		for (auto& pos : vertex_positions)
		{
			pos.x -= center.x;
			pos.y -= center.y;
			pos.z -= center.z;
		}

		CreateRenderData();
	}
	void MeshComponent::RecenterToTop()
	{
		XMFLOAT3 center = aabb.getCenter();
		center.y += aabb.getHalfWidth().y;

		for (auto& pos : vertex_positions)
		{
			pos.x -= center.x;
			pos.y -= center.y;
			pos.z -= center.z;
		}

		CreateRenderData();
	}
	void MeshComponent::RecenterToBottom()
	{
		XMFLOAT3 center = aabb.getCenter();
		center.y -= aabb.getHalfWidth().y;

		for (auto& pos : vertex_positions)
		{
			pos.x -= center.x;
			pos.y -= center.y;
			pos.z -= center.z;
		}

		CreateRenderData();
	}
	void MeshComponent::RecenterTo(float x, float y, float z)
	{
		const XMFLOAT3 center = aabb.getCenter();

		for (auto& pos : vertex_positions)
		{
			pos.x -= center.x - x;
			pos.y -= center.y - y;
			pos.z -= center.z - z;
		}

		CreateRenderData();
	}
	Sphere MeshComponent::GetBoundingSphere() const
	{
		Sphere sphere;
		sphere.center = aabb.getCenter();
		sphere.radius = aabb.getRadius();
		return sphere;
	}
	size_t MeshComponent::GetMemoryUsageCPU() const
	{
		size_t size = 
			vertex_positions.size() * sizeof(XMFLOAT3) +
			vertex_normals.size() * sizeof(XMFLOAT3) +
			vertex_tangents.size() * sizeof(XMFLOAT4) +
			vertex_uvset_0.size() * sizeof(XMFLOAT2) +
			vertex_uvset_1.size() * sizeof(XMFLOAT2) +
			vertex_boneindices.size() * sizeof(XMUINT4) +
			vertex_boneweights.size() * sizeof(XMFLOAT4) +
			vertex_atlas.size() * sizeof(XMFLOAT2) +
			vertex_colors.size() * sizeof(uint32_t) +
			vertex_windweights.size() * sizeof(uint8_t) +
			indices.size() * sizeof(uint32_t);

		for (const MorphTarget& morph : morph_targets)
		{
			size +=
				morph.vertex_positions.size() * sizeof(XMFLOAT3) +
				morph.vertex_normals.size() * sizeof(XMFLOAT3) +
				morph.sparse_indices_positions.size() * sizeof(uint32_t) +
				morph.sparse_indices_normals.size() * sizeof(uint32_t);
		}

		size += GetMemoryUsageBVH();

		return size;
	}
	size_t MeshComponent::GetMemoryUsageGPU() const
	{
		return generalBuffer.desc.size + streamoutBuffer.desc.size + deformBuffer.desc.size;
	}
	size_t MeshComponent::GetMemoryUsageBVH() const
	{
		return
			bvh.nodes.size() * sizeof(BVH::Node) +
			bvh.leaf_indices.size() * sizeof(uint32_t) +
			bvh_leaf_aabbs.size() * sizeof(wi::primitive::AABB);
	}
	size_t MeshComponent::GetClusterCount() const
	{
		size_t cnt = 0;
		for (auto& x : cluster_ranges)
		{
			cnt = std::max(cnt, size_t(x.clusterOffset + x.clusterCount));
		}
		return cnt;
	}
	size_t MeshComponent::CreateSubset()
	{
		wi::vector<MeshSubset> new_subsets;
		int ret = 0;
		const uint32_t lod_count = GetLODCount();
		for (uint32_t lod = 0; lod < lod_count; ++lod)
		{
			uint32_t first_subset = 0;
			uint32_t last_subset = 0;
			GetLODSubsetRange(lod, first_subset, last_subset);
			uint32_t firstIndex = ~0u;
			uint32_t lastIndex = 0u;
			for (uint32_t subsetIndex = first_subset; subsetIndex < last_subset; ++subsetIndex)
			{
				const MeshComponent::MeshSubset& subset = subsets[subsetIndex];
				firstIndex = std::min(firstIndex, subset.indexOffset);
				lastIndex = std::max(lastIndex, subset.indexOffset + subset.indexCount);
				new_subsets.push_back(subset);
			}
			if (lastIndex > firstIndex)
			{
				MeshComponent::MeshSubset& subset = new_subsets.emplace_back();
				subset.indexOffset = firstIndex;
				subset.indexCount = lastIndex - firstIndex;
				if (lod == 0)
				{
					ret = last_subset;
				}
			}
		}
		if (subsets_per_lod > 0)
		{
			subsets_per_lod++;
		}
		std::swap(subsets, new_subsets);
		if (wi::renderer::IsMeshShaderAllowed() || !cluster_ranges.empty())
		{
			// mesh shader needs to rebuild clusters, otherwise not be needed
			CreateRenderData();
		}
		return ret;
	}
	void MeshComponent::DeleteSubset(uint32_t subsetIndexToDelete)
	{
		wi::vector<MeshSubset> new_subsets;
		const uint32_t lod_count = GetLODCount();
		for (uint32_t lod = 0; lod < lod_count; ++lod)
		{
			uint32_t first_subset = 0;
			uint32_t last_subset = 0;
			GetLODSubsetRange(lod, first_subset, last_subset);
			uint32_t firstIndex = ~0u;
			uint32_t lastIndex = 0u;
			for (uint32_t subsetIndex = first_subset; subsetIndex < last_subset; ++subsetIndex)
			{
				if (subsetIndexToDelete != (subsetIndex - first_subset))
				{
					new_subsets.push_back(subsets[subsetIndex]);
				}
			}
		}
		if (subsets_per_lod > 0)
		{
			subsets_per_lod--;
		}
		std::swap(subsets, new_subsets);
		if (wi::renderer::IsMeshShaderAllowed() || !cluster_ranges.empty())
		{
			// mesh shader needs to rebuild clusters, otherwise not be needed
			CreateRenderData();
		}
	}
	void MeshComponent::SetSubsetMaterial(uint32_t subsetIndex, Entity entity)
	{
		const uint32_t lod_count = GetLODCount();
		for (uint32_t lod = 0; lod < lod_count; ++lod)
		{
			uint32_t first_subset = 0;
			uint32_t last_subset = 0;
			GetLODSubsetRange(lod, first_subset, last_subset);
			size_t subset_offset = first_subset + subsetIndex;
			if (subset_offset < last_subset)
			{
				subsets[subset_offset].materialID = entity;
			}
		}
	}
	Entity MeshComponent::GetSubsetMaterial(uint32_t subsetIndex)
	{
		uint32_t first_subset = 0;
		uint32_t last_subset = 0;
		GetLODSubsetRange(0, first_subset, last_subset);
		if (subsetIndex >= first_subset && subsetIndex < last_subset)
		{
			return subsets[subsetIndex].materialID;
		}
		return INVALID_ENTITY;
	}

	void ObjectComponent::ClearLightmap()
	{
		lightmap_render = {};
		lightmap = {};
		lightmapWidth = 0;
		lightmapHeight = 0;
		lightmapIterationCount = 0;
		lightmapTextureData.clear();
		SetLightmapRenderRequest(false);
	}
	void ObjectComponent::SaveLightmap()
	{
		lightmap_render = {};
		if (lightmap.IsValid() && has_flag(lightmap.desc.bind_flags, BindFlag::UNORDERED_ACCESS))
		{
			SetLightmapRenderRequest(false);

			bool success = wi::helper::saveTextureToMemory(lightmap, lightmapTextureData);
			assert(success);

#ifdef OPEN_IMAGE_DENOISE
			if (success)
			{
				size_t width = (size_t)lightmapWidth;
				size_t height = (size_t)lightmapHeight;
				{
					// https://github.com/OpenImageDenoise/oidn#c11-api-example

					// Create an Intel Open Image Denoise device
					static oidn::DeviceRef device = oidn::newDevice();
					static bool init = false;
					if (!init)
					{
						device.commit();
						init = true;
					}

					oidn::BufferRef lightmapTextureData_buffer = device.newBuffer(lightmapTextureData.size());
					oidn::BufferRef texturedata_dst_buffer = device.newBuffer(lightmapTextureData.size());

					lightmapTextureData_buffer.write(0, lightmapTextureData.size(), lightmapTextureData.data());

					// Create a denoising filter
					oidn::FilterRef filter = device.newFilter("RTLightmap");
					filter.setImage("color", lightmapTextureData_buffer, oidn::Format::Half3, width, height, 0, sizeof(XMHALF4));
					filter.setImage("output", texturedata_dst_buffer, oidn::Format::Half3, width, height, 0, sizeof(XMHALF4));
					filter.commit();

					// Filter the image
					filter.execute();

					// Check for errors
					const char* errorMessage;
					auto error = device.getError(errorMessage);
					if (error != oidn::Error::None && error != oidn::Error::Cancelled)
					{
						wi::backlog::post(std::string("[OpenImageDenoise error] ") + errorMessage);
					}
					else
					{
						texturedata_dst_buffer.read(0, lightmapTextureData.size(), lightmapTextureData.data());
					}
				}
			}
#endif // OPEN_IMAGE_DENOISE

			CompressLightmap();

			wi::texturehelper::CreateTexture(lightmap, lightmapTextureData.data(), lightmapWidth, lightmapHeight, lightmap.desc.format);
			wi::graphics::GetDevice()->SetName(&lightmap, "lightmap");
		}
	}
	void ObjectComponent::CompressLightmap()
	{
		if (IsLightmapDisableBlockCompression())
		{
			// Simple packing to R11G11B10_FLOAT format on CPU:
			using namespace PackedVector;
			wi::vector<uint8_t> packed_data;
			packed_data.resize(sizeof(XMFLOAT3PK) * lightmapWidth * lightmapHeight);
			XMFLOAT3PK* packed_ptr = (XMFLOAT3PK*)packed_data.data();
			XMHALF4* raw_ptr = (XMHALF4*)lightmapTextureData.data();

			uint32_t texelcount = lightmapWidth * lightmapHeight;
			for (uint32_t i = 0; i < texelcount; ++i)
			{
				XMStoreFloat3PK(packed_ptr + i, XMLoadHalf4(raw_ptr + i));
			}

			lightmapTextureData = std::move(packed_data);
			lightmap.desc.format = Format::R11G11B10_FLOAT;
			lightmap.desc.bind_flags = BindFlag::SHADER_RESOURCE;
		}
		else
		{
			// BC6 compress on GPU:
			wi::texturehelper::CreateTexture(lightmap, lightmapTextureData.data(), lightmapWidth, lightmapHeight, lightmap.desc.format);
			TextureDesc desc = lightmap.desc;
			desc.format = Format::BC6H_UF16;
			desc.bind_flags = BindFlag::SHADER_RESOURCE;
			Texture bc6tex;
			GraphicsDevice* device = GetDevice();
			device->CreateTexture(&desc, nullptr, &bc6tex);
			CommandList cmd = device->BeginCommandList();
			wi::renderer::BlockCompress(lightmap, bc6tex, cmd);
			wi::helper::saveTextureToMemory(bc6tex, lightmapTextureData); // internally waits for GPU completion
			lightmap.desc = desc;
		}
	}
	void ObjectComponent::DeleteRenderData()
	{
		vb_ao = {};
		vb_ao_srv = -1;
	}
	void ObjectComponent::CreateRenderData()
	{
		DeleteRenderData();

		GraphicsDevice* device = wi::graphics::GetDevice();

		if (!vertex_ao.empty())
		{
			GPUBufferDesc desc;
			desc.bind_flags = BindFlag::SHADER_RESOURCE;
			desc.size = sizeof(Vertex_AO) * vertex_ao.size();
			desc.format = Vertex_AO::FORMAT;

			auto fill_ao = [&](void* data) {
				std::memcpy(data, vertex_ao.data(), vertex_ao.size());
			};

			bool success = device->CreateBuffer2(&desc, fill_ao, &vb_ao);
			assert(success);
			device->SetName(&vb_ao, "ObjectComponent::vb_ao");

			vb_ao_srv = device->GetDescriptorIndex(&vb_ao, SubresourceType::SRV);
		}
	}

	void EnvironmentProbeComponent::CreateRenderData()
	{
		if (!textureName.empty() && !resource.IsValid())
		{
			resource = wi::resourcemanager::Load(textureName);
		}
		if (resource.IsValid())
		{
			texture = resource.GetTexture();
			subresource = resource.GetTextureSRGBSubresource();
			SetDirty(false);
			return;
		}
		resolution = wi::math::GetNextPowerOfTwo(resolution);
		if (texture.IsValid() && resolution == texture.desc.width)
			return;
		SetDirty();

		GraphicsDevice* device = wi::graphics::GetDevice();

		TextureDesc desc;
		desc.array_size = 6;
		desc.height = resolution;
		desc.width = resolution;
		desc.usage = Usage::DEFAULT;
		desc.format = Format::BC6H_UF16;
		desc.sample_count = 1; // Note that this texture is always non-MSAA, even if probe is rendered as MSAA, because this contains resolved result
		desc.bind_flags = BindFlag::SHADER_RESOURCE;
		desc.mip_levels = GetMipCount(resolution, resolution, 1, 16);
		desc.misc_flags = ResourceMiscFlag::TEXTURECUBE;
		desc.layout = ResourceState::SHADER_RESOURCE;
		device->CreateTextureZeroed(&desc, &texture);
		device->SetName(&texture, "EnvironmentProbeComponent::texture");
		subresource = -1;
	}
	void EnvironmentProbeComponent::DeleteResource()
	{
		if (resource.IsValid())
		{
			// only delete these if resource is actually valid!
			resource = {};
			texture = {};
			textureName = {};
		}
	}
	size_t EnvironmentProbeComponent::GetMemorySizeInBytes() const
	{
		return ComputeTextureMemorySizeInBytes(texture.desc);
	}

	AnimationComponent::AnimationChannel::PathDataType AnimationComponent::AnimationChannel::GetPathDataType() const
	{
		switch (path)
		{
		case wi::scene::AnimationComponent::AnimationChannel::Path::TRANSLATION:
			return PathDataType::Float3;
		case wi::scene::AnimationComponent::AnimationChannel::Path::ROTATION:
			return PathDataType::Float4;
		case wi::scene::AnimationComponent::AnimationChannel::Path::SCALE:
			return PathDataType::Float3;
		case wi::scene::AnimationComponent::AnimationChannel::Path::WEIGHTS:
			return PathDataType::Weights;

		case wi::scene::AnimationComponent::AnimationChannel::Path::LIGHT_COLOR:
			return PathDataType::Float3;
		case wi::scene::AnimationComponent::AnimationChannel::Path::LIGHT_INTENSITY:
		case wi::scene::AnimationComponent::AnimationChannel::Path::LIGHT_RANGE:
		case wi::scene::AnimationComponent::AnimationChannel::Path::LIGHT_INNERCONE:
		case wi::scene::AnimationComponent::AnimationChannel::Path::LIGHT_OUTERCONE:
			return PathDataType::Float;

		case wi::scene::AnimationComponent::AnimationChannel::Path::SOUND_PLAY:
		case wi::scene::AnimationComponent::AnimationChannel::Path::SOUND_STOP:
			return PathDataType::Event;
		case wi::scene::AnimationComponent::AnimationChannel::Path::SOUND_VOLUME:
			return PathDataType::Float;

		case wi::scene::AnimationComponent::AnimationChannel::Path::EMITTER_EMITCOUNT:
			return PathDataType::Float;

		case wi::scene::AnimationComponent::AnimationChannel::Path::CAMERA_FOV:
		case wi::scene::AnimationComponent::AnimationChannel::Path::CAMERA_FOCAL_LENGTH:
		case wi::scene::AnimationComponent::AnimationChannel::Path::CAMERA_APERTURE_SIZE:
			return PathDataType::Float;
		case wi::scene::AnimationComponent::AnimationChannel::Path::CAMERA_APERTURE_SHAPE:
			return PathDataType::Float2;

		case wi::scene::AnimationComponent::AnimationChannel::Path::SCRIPT_PLAY:
		case wi::scene::AnimationComponent::AnimationChannel::Path::SCRIPT_STOP:
			return PathDataType::Event;

		case wi::scene::AnimationComponent::AnimationChannel::Path::MATERIAL_COLOR:
		case wi::scene::AnimationComponent::AnimationChannel::Path::MATERIAL_EMISSIVE:
		case wi::scene::AnimationComponent::AnimationChannel::Path::MATERIAL_TEXMULADD:
			return PathDataType::Float4;
		case wi::scene::AnimationComponent::AnimationChannel::Path::MATERIAL_ROUGHNESS:
		case wi::scene::AnimationComponent::AnimationChannel::Path::MATERIAL_REFLECTANCE:
		case wi::scene::AnimationComponent::AnimationChannel::Path::MATERIAL_METALNESS:
			return PathDataType::Float;

		default:
			assert(0);
			break;
		}
		return PathDataType::Event;
	}

	void SoftBodyPhysicsComponent::CreateFromMesh(MeshComponent& mesh)
	{
		if (weights.size() != mesh.vertex_positions.size())
		{
			weights.resize(mesh.vertex_positions.size(), 1.0f);
		}
		if (physicsIndices.empty())
		{
			bool pinning_required = false;
			wi::vector<uint32_t> source;
			uint32_t first_subset = 0;
			uint32_t last_subset = 0;
			mesh.GetLODSubsetRange(0, first_subset, last_subset);
			for (uint32_t subsetIndex = first_subset; subsetIndex < last_subset; ++subsetIndex)
			{
				const MeshComponent::MeshSubset& subset = mesh.subsets[subsetIndex];
				const uint32_t* indices = mesh.indices.data() + subset.indexOffset;
				for (uint32_t i = 0; i < subset.indexCount; ++i)
				{
					source.push_back(indices[i]);
					pinning_required |= weights[indices[i]] == 0;
				}
			}
			physicsIndices.resize(source.size());

			if (pinning_required)
			{
				// If there is pinning, we need to use precise LOD to retain difference between pinned and soft vertices:
				wi::vector<XMFLOAT4> vertices(mesh.vertex_positions.size());
				for (size_t i = 0; i < mesh.vertex_positions.size(); ++i)
				{
					vertices[i].x = mesh.vertex_positions[i].x;
					vertices[i].y = mesh.vertex_positions[i].y;
					vertices[i].z = mesh.vertex_positions[i].z;
					vertices[i].w = weights[i] == 0 ? 1.0f : 0.0f;
				}

				// Generate shadow indices for position+weight-only stream:
				wi::vector<uint32_t> shadow_indices(source.size());
				meshopt_generateShadowIndexBuffer(
					shadow_indices.data(), source.data(), source.size(),
					vertices.data(), vertices.size(), sizeof(XMFLOAT4), sizeof(XMFLOAT4)
				);

				size_t result = 0;
				size_t target_index_count = size_t(shadow_indices.size() * saturate(detail)) / 3 * 3;
				float target_error = 1 - saturate(detail);
				int tries = 0;
				while (result == 0 && tries < 100)
				{
					result = meshopt_simplify(
						&physicsIndices[0],
						&shadow_indices[0],
						shadow_indices.size(),
						(const float*)&mesh.vertex_positions[0],
						mesh.vertex_positions.size(),
						sizeof(XMFLOAT3),
						target_index_count,
						target_error
					);
					target_error *= 0.5f;
				}
				assert(result > 0);
				physicsIndices.resize(result);
			}
			else
			{
				// Sloppy LOD can be used if no pinning is required:
				size_t result = 0;
				size_t target_index_count = 0;
				float target_error = sqr(1 - saturate(detail));
				int tries = 0;
				while (result == 0 && tries < 100)
				{
					result = meshopt_simplifySloppy(
						&physicsIndices[0],
						&source[0],
						source.size(),
						(const float*)&mesh.vertex_positions[0],
						mesh.vertex_positions.size(),
						sizeof(XMFLOAT3),
						target_index_count,
						target_error
					);
					target_error *= 0.5f;
				}
				assert(result > 0);
				physicsIndices.resize(result);
			}

			physicsIndices.shrink_to_fit();

			// Remap physics indices to point to physics indices:
			physicsToGraphicsVertexMapping.clear();
			wi::unordered_map<uint32_t, size_t> physicsVertices;
			for (size_t i = 0; i < physicsIndices.size(); ++i)
			{
				const uint32_t graphicsInd = physicsIndices[i];
				if (physicsVertices.count(graphicsInd) == 0)
				{
					physicsVertices[graphicsInd] = physicsToGraphicsVertexMapping.size();
					physicsToGraphicsVertexMapping.push_back(graphicsInd);
				}
				physicsIndices[i] = (uint32_t)physicsVertices[graphicsInd];
			}
			physicsToGraphicsVertexMapping.shrink_to_fit();

			// BoneQueue is used for assigning the highest weighted fixed number of bones (soft body nodes) to a graphics vertex
			static constexpr int influence = 8;
			struct BoneQueue
			{
				struct Bone
				{
					uint32_t index = 0;
					float weight = 0;
					constexpr bool operator<(const Bone& other) const { return weight < other.weight; }
					constexpr bool operator>(const Bone& other) const { return weight > other.weight; }
				};
				Bone bones[influence];
				constexpr void add(uint32_t index, float weight)
				{
					int mini = 0;
					for (int i = 1; i < arraysize(bones); ++i)
					{
						if (bones[i].weight < bones[mini].weight)
						{
							mini = i;
						}
					}
					if (weight > bones[mini].weight)
					{
						bones[mini].weight = weight;
						bones[mini].index = index;
					}
				}
				void finalize()
				{
					std::sort(bones, bones + arraysize(bones), std::greater<Bone>());
					// Note: normalization of bone weights will be done in MeshComponent::CreateRenderData()
				}
				constexpr XMUINT4 get_indices() const
				{
					return XMUINT4(
						influence < 1 ? 0 : bones[0].index,
						influence < 2 ? 0 : bones[1].index,
						influence < 3 ? 0 : bones[2].index,
						influence < 4 ? 0 : bones[3].index
					);
				}
				constexpr XMUINT4 get_indices2() const
				{
					return XMUINT4(
						influence < 5 ? 0 : bones[4].index,
						influence < 6 ? 0 : bones[5].index,
						influence < 7 ? 0 : bones[6].index,
						influence < 8 ? 0 : bones[7].index
					);
				}
				constexpr XMFLOAT4 get_weights() const
				{
					return XMFLOAT4(
						influence < 1 ? 0 : bones[0].weight,
						influence < 2 ? 0 : bones[1].weight,
						influence < 3 ? 0 : bones[2].weight,
						influence < 4 ? 0 : bones[3].weight
					);
				}
				constexpr XMFLOAT4 get_weights2() const
				{
					return XMFLOAT4(
						influence < 5 ? 0 : bones[4].weight,
						influence < 6 ? 0 : bones[5].weight,
						influence < 7 ? 0 : bones[6].weight,
						influence < 8 ? 0 : bones[7].weight
					);
				}
			};

			// Create skinning bone vertex data:
			mesh.vertex_boneindices.resize(mesh.vertex_positions.size());
			mesh.vertex_boneweights.resize(mesh.vertex_positions.size());
			if (influence > 4)
			{
				mesh.vertex_boneindices2.resize(mesh.vertex_positions.size());
				mesh.vertex_boneweights2.resize(mesh.vertex_positions.size());
			}
			wi::jobsystem::context ctx;
			wi::jobsystem::Dispatch(ctx, (uint32_t)mesh.vertex_positions.size(), 64, [&](wi::jobsystem::JobArgs args) {
				const XMFLOAT3 position = mesh.vertex_positions[args.jobIndex];

				BoneQueue bones;
				for (size_t physicsInd = 0; physicsInd < physicsToGraphicsVertexMapping.size(); ++physicsInd)
				{
					const uint32_t graphicsInd = physicsToGraphicsVertexMapping[physicsInd];
					const XMFLOAT3 position2 = mesh.vertex_positions[graphicsInd];
					const float dist = wi::math::DistanceSquared(position, position2);
					// Note: 0.01 correction is carefully tweaked so that cloth_test and sponza curtains look good
					// (larger values blow up the curtains, lower values make the shading of the cloth look bad)
					const float weight = 1.0f / (0.01f + dist);
					bones.add((uint32_t)physicsInd, weight);
				}

				bones.finalize();
				mesh.vertex_boneindices[args.jobIndex] = bones.get_indices();
				mesh.vertex_boneweights[args.jobIndex] = bones.get_weights();
				if (influence > 4)
				{
					mesh.vertex_boneindices2[args.jobIndex] = bones.get_indices2();
					mesh.vertex_boneweights2[args.jobIndex] = bones.get_weights2();
				}
			});
			wi::jobsystem::Wait(ctx);
			mesh.CreateRenderData();
		}
	}

	void CameraComponent::CreateOrtho(float newWidth, float newHeight, float newNear, float newFar, float newVerticalSize)
	{
		zNearP = newNear;
		zFarP = newFar;
		width = newWidth;
		height = newHeight;
		ortho_vertical_size = newVerticalSize;

		SetCustomProjectionEnabled(false);
		SetOrtho(true);
		SetDirty();

		UpdateCamera();
	}
	void CameraComponent::CreatePerspective(float newWidth, float newHeight, float newNear, float newFar, float newFOV)
	{
		zNearP = newNear;
		zFarP = newFar;
		width = newWidth;
		height = newHeight;
		fov = newFOV;

		SetCustomProjectionEnabled(false);
		SetOrtho(false);
		SetDirty();

		UpdateCamera();
	}
	inline float compute_inverse_lineardepth(float lin, float znear, float zfar)
	{
		float z_n = ((lin - 2 * zfar) * znear + zfar * lin) / (lin * znear - zfar * lin);
		float z = (z_n + 1) * 0.5f;
		return z;
	}
	float CameraComponent::ComputeOrthoVerticalSizeFromPerspective(float dist)
	{
		dist = std::abs(dist);
		float z = compute_inverse_lineardepth(dist, zNearP, zFarP);
		XMMATRIX P = XMMatrixPerspectiveFovLH(fov, width / height, zFarP, zNearP); // reverse zbuffer!
		XMMATRIX Unproj = XMMatrixInverse(nullptr, P);
		XMVECTOR Ptop = XMVector3TransformCoord(XMVectorSet(0, 1, z, 1), Unproj);
		XMVECTOR Pbottom = XMVector3TransformCoord(XMVectorSet(0, -1, z, 1), Unproj);
		return XMVectorGetX(XMVector3Length(Ptop - Pbottom));
	}
	void CameraComponent::UpdateCamera()
	{
		if (!IsCustomProjectionEnabled())
		{
			XMMATRIX P;

			if (IsOrtho())
			{
				float aspect = width / height;
				float ortho_width = ortho_vertical_size * aspect;
				float ortho_height = ortho_vertical_size;
				P = XMMatrixOrthographicLH(ortho_width, ortho_height, zFarP, zNearP); // reverse zbuffer!
			}
			else
			{
				P = XMMatrixPerspectiveFovLH(fov, width / height, zFarP, zNearP); // reverse zbuffer!
			}

			P = P * XMMatrixTranslation(jitter.x, jitter.y, 0);

			XMStoreFloat4x4(&Projection, P);
		}

		XMVECTOR _Eye = XMLoadFloat3(&Eye);
		XMVECTOR _At = XMLoadFloat3(&At);
		XMVECTOR _Up = XMLoadFloat3(&Up);

		XMMATRIX _V = XMMatrixLookToLH(_Eye, _At, _Up);
		XMStoreFloat4x4(&View, _V);

		XMMATRIX _P = XMLoadFloat4x4(&Projection);
		XMMATRIX _InvP = XMMatrixInverse(nullptr, _P);
		XMStoreFloat4x4(&InvProjection, _InvP);

		XMMATRIX _VP = XMMatrixMultiply(_V, _P);
		XMStoreFloat4x4(&VP, _VP);
		XMMATRIX _InvV = XMMatrixInverse(nullptr, _V);
		XMStoreFloat4x4(&InvView, _InvV);
		XMStoreFloat3x3(&rotationMatrix, _InvV);
		XMStoreFloat4x4(&InvVP, XMMatrixInverse(nullptr, _VP));

		frustum.Create(_VP);
	}
	void CameraComponent::TransformCamera(const XMMATRIX& W)
	{
		XMVECTOR _Eye = XMVector3Transform(XMVectorSet(0, 0, 0, 1), W);
		XMVECTOR _At = XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(0, 0, 1, 0), W));
		XMVECTOR _Up = XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(0, 1, 0, 0), W));

		XMMATRIX _V = XMMatrixLookToLH(_Eye, _At, _Up);
		XMStoreFloat4x4(&View, _V);

		XMStoreFloat3x3(&rotationMatrix, XMMatrixInverse(nullptr, _V));

		XMStoreFloat3(&Eye, _Eye);
		XMStoreFloat3(&At, _At);
		XMStoreFloat3(&Up, _Up);
	}
	void CameraComponent::Reflect(const XMFLOAT4& plane)
	{
		XMVECTOR _Eye = XMLoadFloat3(&Eye);
		XMVECTOR _At = XMLoadFloat3(&At);
		XMVECTOR _Up = XMLoadFloat3(&Up);
		XMMATRIX _Ref = XMMatrixReflect(XMLoadFloat4(&plane));

		clipPlaneOriginal = plane;

		// reverse clipping if behind clip plane ("if underwater")
		clipPlane = plane;
		float d = XMVectorGetX(XMPlaneDotCoord(XMLoadFloat4(&clipPlane), _Eye));
		if (d < 0)
		{
			clipPlane.x *= -1;
			clipPlane.y *= -1;
			clipPlane.z *= -1;
			clipPlane.w *= -1;
		}

		_Eye = XMVector3Transform(_Eye, _Ref);
		_At = XMVector3TransformNormal(_At, _Ref);
		_Up = XMVector3TransformNormal(_Up, _Ref);

		XMStoreFloat3(&Eye, _Eye);
		XMStoreFloat3(&At, _At);
		XMStoreFloat3(&Up, _Up);

		UpdateCamera();
	}
	void CameraComponent::Lerp(const CameraComponent& a, const CameraComponent& b, float t)
	{
		SetDirty();

		width = wi::math::Lerp(a.width, b.width, t);
		height = wi::math::Lerp(a.height, b.height, t);
		zNearP = wi::math::Lerp(a.zNearP, b.zNearP, t);
		zFarP = wi::math::Lerp(a.zFarP, b.zFarP, t);
		fov = wi::math::Lerp(a.fov, b.fov, t);
		focal_length = wi::math::Lerp(a.focal_length, b.focal_length, t);
		aperture_size = wi::math::Lerp(a.aperture_size, b.aperture_size, t);
		aperture_shape = wi::math::Lerp(a.aperture_shape, b.aperture_shape, t);
	}

	void ScriptComponent::CreateFromFile(const std::string& filename)
	{
		this->filename = filename;
		resource = wi::resourcemanager::Load(filename);
		script.clear(); // will be created on first Update()
	}

	void SoundComponent::Play()
	{
		_flags |= PLAYING;
		wi::audio::Play(&soundinstance);
	}
	void SoundComponent::Stop()
	{
		_flags &= ~PLAYING;
		wi::audio::Stop(&soundinstance);
	}
	void SoundComponent::SetLooped(bool value)
	{
		soundinstance.SetLooped(value);
		if (value)
		{
			_flags |= LOOPED;
			wi::audio::CreateSoundInstance(&soundResource.GetSound(), &soundinstance);
		}
		else
		{
			_flags &= ~LOOPED;
			wi::audio::ExitLoop(&soundinstance);
		}
	}
	void SoundComponent::SetDisable3D(bool value)
	{
		if (value)
		{
			_flags |= DISABLE_3D;
		}
		else
		{
			_flags &= ~DISABLE_3D;
		}
		wi::audio::CreateSoundInstance(&soundResource.GetSound(), &soundinstance);
	}

	float VideoComponent::GetLength() const
	{
		if (!videoResource.IsValid())
			return 0;
		return videoResource.GetVideo().duration_seconds;
	}
	void VideoComponent::Seek(float timerSeconds)
	{
		wi::video::Seek(&videoinstance, timerSeconds);
	}

	bool HumanoidComponent::IsValid() const
	{
		if (bones[size_t(HumanoidBone::Hips)] == INVALID_ENTITY)
			return false;
		if (bones[size_t(HumanoidBone::Spine)] == INVALID_ENTITY)
			return false;
		if (bones[size_t(HumanoidBone::Head)] == INVALID_ENTITY)
			return false;

		if (bones[size_t(HumanoidBone::LeftUpperLeg)] == INVALID_ENTITY)
			return false;
		if (bones[size_t(HumanoidBone::LeftLowerLeg)] == INVALID_ENTITY)
			return false;
		if (bones[size_t(HumanoidBone::LeftFoot)] == INVALID_ENTITY)
			return false;
		if (bones[size_t(HumanoidBone::RightUpperLeg)] == INVALID_ENTITY)
			return false;
		if (bones[size_t(HumanoidBone::RightLowerLeg)] == INVALID_ENTITY)
			return false;
		if (bones[size_t(HumanoidBone::RightFoot)] == INVALID_ENTITY)
			return false;

		if (bones[size_t(HumanoidBone::LeftUpperArm)] == INVALID_ENTITY)
			return false;
		if (bones[size_t(HumanoidBone::LeftLowerArm)] == INVALID_ENTITY)
			return false;
		if (bones[size_t(HumanoidBone::LeftHand)] == INVALID_ENTITY)
			return false;
		if (bones[size_t(HumanoidBone::RightUpperArm)] == INVALID_ENTITY)
			return false;
		if (bones[size_t(HumanoidBone::RightLowerArm)] == INVALID_ENTITY)
			return false;
		if (bones[size_t(HumanoidBone::RightHand)] == INVALID_ENTITY)
			return false;

		return true;
	}

	void CharacterComponent::Move(const XMFLOAT3& direction)
	{
		movement = direction;
	}
	void CharacterComponent::Strafe(const XMFLOAT3& direction)
	{
		XMMATRIX facing_rot = XMMatrixLookToLH(XMVectorZero(), XMLoadFloat3(&facing), XMVectorSet(0, 1, 0, 0));
		facing_rot = XMMatrixInverse(nullptr, facing_rot);
		XMVECTOR dir = XMLoadFloat3(&direction);
		dir = XMVector3TransformNormal(dir, facing_rot);
		XMFLOAT3 absolute_direction;
		XMStoreFloat3(&absolute_direction, dir);
		Move(absolute_direction);
	}
	void CharacterComponent::Jump(float amount)
	{
		velocity.y = amount;
	}
	void CharacterComponent::Turn(const XMFLOAT3& direction)
	{
		facing_next = direction;
	}
	void CharacterComponent::Lean(float amount)
	{
		leaning_next = amount;
	}
	void CharacterComponent::Shake(float horizontal, float vertical, float frequency, float decay)
	{
		shake_horizontal = horizontal;
		shake_vertical = vertical;
		shake_frequency = frequency;
		shake_decay = decay;
		shake_timer = 0;
	}
	void CharacterComponent::AddAnimation(Entity entity)
	{
		animations.push_back(entity);
	}
	void CharacterComponent::PlayAnimation(Entity entity)
	{
		if (currentAnimation != entity)
		{
			reset_anim = true;
			currentAnimation = entity;
			anim_timer = 0;
			anim_ended = false;
		}
	}
	void CharacterComponent::StopAnimation()
	{
		currentAnimation = INVALID_ENTITY;
		anim_timer = 0;
		anim_ended = true;
	}
	void CharacterComponent::SetAnimationAmount(float amount)
	{
		anim_amount = amount;
	}
	float CharacterComponent::GetAnimationAmount() const
	{
		return anim_amount;
	}
	float CharacterComponent::GetAnimationTimer() const
	{
		return anim_timer;
	}
	bool CharacterComponent::IsAnimationEnded() const
	{
		return anim_ended;
	}
	void CharacterComponent::SetPosition(const XMFLOAT3& value)
	{
		position = value;
		position_prev = value;
	}
	XMFLOAT3 CharacterComponent::GetPosition() const
	{
		return position;
	}
	XMFLOAT3 CharacterComponent::GetPositionInterpolated() const
	{
		return wi::math::Lerp(position_prev, position, alpha);
	}
	void CharacterComponent::SetVelocity(const XMFLOAT3& value)
	{
		velocity = value;
	}
	XMFLOAT3 CharacterComponent::GetVelocity() const
	{
		return velocity;
	}
	Capsule CharacterComponent::GetCapsule() const
	{
		return Capsule(position, XMFLOAT3(position.x, position.y + height, position.z), width);
	}
	void CharacterComponent::SetFacing(const XMFLOAT3& value)
	{
		facing_next = value;
		facing = value;
	}
	XMFLOAT3 CharacterComponent::GetFacing() const
	{
		return facing_next;
	}
	XMFLOAT3 CharacterComponent::GetFacingSmoothed() const
	{
		return facing;
	}
	float CharacterComponent::GetLeaning() const
	{
		return leaning_next;
	}
	float CharacterComponent::GetLeaningSmoothed() const
	{
		return leaning;
	}
	bool CharacterComponent::IsGrounded() const
	{
		return ground_intersect;
	}
	bool CharacterComponent::IsWallIntersect() const
	{
		return wall_intersect;
	}
	bool CharacterComponent::IsSwimming() const
	{
		return swimming;
	}
	void CharacterComponent::SetFootPlacementEnabled(bool value)
	{
		foot_placement_enabled = value;
	}
	bool CharacterComponent::IsFootPlacementEnabled() const
	{
		return foot_placement_enabled;
	}
	void CharacterComponent::SetPathGoal(const XMFLOAT3& goal, const wi::VoxelGrid* voxelgrid)
	{
		this->goal = goal;
		this->voxelgrid = voxelgrid;
		process_goal = true;
	}
	void CharacterComponent::SetActive(bool value)
	{
		if (value)
		{
			_flags |= ACTIVE;
		}
		else
		{
			_flags &= ~ACTIVE;
		}
	}
	bool CharacterComponent::IsActive() const
	{
		return _flags & ACTIVE;
	}

	XMMATRIX SplineComponent::EvaluateSplineAt(float t) const
	{
		// Notes:
		//	- This function uses the spline_node_transforms which are precomputed before using this by the scene's RunSplineUpdateSystem()
		//	- it uses _local members of the transforms, but they can be either wlocal or world space, depending on when we use it and what was stored in them at that point
		//		for example mesh updates will use local spaces, but terrain updates will use world spaces
		//	- precomputed_node_distances must be updated before this, it is done by RunSplineUpdateSystem()
		//		this is made to avoid computing distances every time we call this which might be a lot

		if (spline_node_transforms.empty())
			return {};
		if (spline_node_transforms.size() == 1)
			return spline_node_transforms[0].GetWorldMatrix();

		if (spline_node_transforms.size() == 2)
		{
			XMVECTOR P0 = XMLoadFloat3(&spline_node_transforms[0].translation_local);
			XMVECTOR P1 = XMLoadFloat3(&spline_node_transforms[1].translation_local);

			XMVECTOR W0 = XMVectorReplicate(spline_node_transforms[0].scale_local.x);
			XMVECTOR W1 = XMVectorReplicate(spline_node_transforms[1].scale_local.x);

			XMVECTOR Q0 = XMQuaternionNormalize(XMLoadFloat4(&spline_node_transforms[0].rotation_local));
			XMVECTOR Q1 = XMQuaternionNormalize(XMLoadFloat4(&spline_node_transforms[1].rotation_local));

			XMVECTOR P = XMVectorLerp(P0, P1, t);
			XMVECTOR Q = XMQuaternionNormalize(XMQuaternionSlerp(Q0, Q1, t));
			XMVECTOR W = XMVectorLerp(W0, W1, t);
			XMVECTOR N = XMVector3Normalize(XMVector3Rotate(XMVectorSet(0, 1, 0, 0), Q));
			XMVECTOR T = XMVector3Normalize(P1 - P0);
			XMVECTOR B = XMVector3Normalize(XMVector3Cross(T, N));
			N = XMVector3Normalize(XMVector3Cross(B, T));
			B *= XMVectorGetX(W); // width offset
			N *= XMVectorGetX(W); // width offset
			N = XMVectorSetW(N, 0);
			T = XMVectorSetW(T, 0);
			B = XMVectorSetW(B, 0);
			P = XMVectorSetW(P, 1);
			XMMATRIX M = { B, N, T, P };
			return M;
		}

		int cnt = (int)spline_node_transforms.size();
		int first = 0;
		int second = 1;
		int beforelast = cnt - 1;
		if (IsLooped())
		{
			first = cnt - 1;
			second = first + 1;
			beforelast++;
		}

		float tdist = t * precomputed_total_distance;
		int t0 = 0; // prev
		int t1 = 0; // current
		int t2 = 1; // next
		int t3 = 1; // after next
		float tmid = 0;

		// This is similar to a keyframe search:
		float total_distance = 0;
		for (int i = 0; i < beforelast; ++i)
		{
			float dist_prev = total_distance;
			total_distance += precomputed_node_distances[i];
			if (total_distance >= tdist)
			{
				if (IsLooped())
				{
					t0 = (i + first - 1) % cnt;
					t1 = (i + first) % cnt;
					t2 = (i + second) % cnt;
					t3 = (i + second + 1) % cnt;
				}
				else
				{
					t0 = std::max(0, i - 1);
					t1 = i;
					t2 = i + 1;
					t3 = std::min(i + 2, cnt - 1);
				}
				tmid = saturate(inverse_lerp(dist_prev, total_distance, tdist));
				break;
			}
		}

		XMVECTOR P0 = XMLoadFloat3(&spline_node_transforms[t0].translation_local);
		XMVECTOR P1 = XMLoadFloat3(&spline_node_transforms[t1].translation_local);
		XMVECTOR P2 = XMLoadFloat3(&spline_node_transforms[t2].translation_local);
		XMVECTOR P3 = XMLoadFloat3(&spline_node_transforms[t3].translation_local);

		if (t1 == t0)
		{
			// when P0 == P1, centripetal catmull doesn't work, so we have to do a dummy control point
			P0 += P1 - P2;
		}
		if (t2 == t3)
		{
			// when P2 == P3, centripetal catmull doesn't work, so we have to do a dummy control point
			P3 += P2 - P1;
		}

		XMVECTOR W0 = XMVectorReplicate(spline_node_transforms[t0].scale_local.x);
		XMVECTOR W1 = XMVectorReplicate(spline_node_transforms[t1].scale_local.x);
		XMVECTOR W2 = XMVectorReplicate(spline_node_transforms[t2].scale_local.x);
		XMVECTOR W3 = XMVectorReplicate(spline_node_transforms[t3].scale_local.x);

		XMVECTOR Q0 = XMQuaternionNormalize(XMLoadFloat4(&spline_node_transforms[t0].rotation_local));
		XMVECTOR Q1 = XMQuaternionNormalize(XMLoadFloat4(&spline_node_transforms[t1].rotation_local));
		XMVECTOR Q2 = XMQuaternionNormalize(XMLoadFloat4(&spline_node_transforms[t2].rotation_local));
		XMVECTOR Q3 = XMQuaternionNormalize(XMLoadFloat4(&spline_node_transforms[t3].rotation_local));

		XMVECTOR P = wi::math::CatmullRomCentripetal(P0, P1, P2, P3, tmid);
		XMVECTOR P_prev = wi::math::CatmullRomCentripetal(P0, P1, P2, P3, saturate(tmid - 0.01f));
		XMVECTOR P_next = wi::math::CatmullRomCentripetal(P0, P1, P2, P3, saturate(tmid + 0.01f));
		XMVECTOR squadA, squadB, squadC;
		XMQuaternionSquadSetup(&squadA, &squadB, &squadC, Q0, Q1, Q2, Q3);
		XMVECTOR Q = XMQuaternionNormalize(XMQuaternionSquad(Q1, squadA, squadB, squadC, tmid));
		XMVECTOR W = XMVectorCatmullRom(W0, W1, W2, W3, tmid);
		XMVECTOR N = XMVector3Normalize(XMVector3Rotate(XMVectorSet(0, 1, 0, 0), Q));
		XMVECTOR T = XMVector3Normalize(P_next - P_prev);
		XMVECTOR B = XMVector3Normalize(XMVector3Cross(T, N));
		N = XMVector3Normalize(XMVector3Cross(B, T));
		B *= XMVectorGetX(W); // width offset
		N *= XMVectorGetX(W); // width offset
		N = XMVectorSetW(N, 0);
		T = XMVectorSetW(T, 0);
		B = XMVectorSetW(B, 0);
		P = XMVectorSetW(P, 1);
		XMMATRIX M = { B, N, T, P };
		return M;
	}
	XMVECTOR SplineComponent::ClosestPointOnSpline(const XMVECTOR& P, int steps) const
	{
		if (spline_node_transforms.empty())
			return XMVectorZero();
		if (spline_node_transforms.size() == 1)
			return XMLoadFloat3(&spline_node_transforms[0].translation_local);

		steps *= (int)spline_node_transforms.size();
		float mindist = FLT_MAX;
		XMVECTOR MIN = XMVectorZero();
		XMVECTOR A = wi::math::GetPosition(EvaluateSplineAt(0.0f));
		for (int i = 1; i < steps; ++i)
		{
			const float t = float(i) / float(steps - 1);
			const XMMATRIX M = EvaluateSplineAt(t);
			XMVECTOR R = wi::math::GetRight(M);
			float nodewidth = XMVectorGetX(XMVector3Length(R));
			nodewidth *= width;
			R = XMVector3Normalize(R) * nodewidth;
			const XMVECTOR B = wi::math::GetPosition(M);
			XMVECTOR C = wi::math::ClosestPointOnLineSegment(A, B, P); // point on spline center
			C = wi::math::ClosestPointOnLineSegment(C - R, C + R, P); // extruded segment by spline width
			const float dist = wi::math::Distance(P, C);
			if (dist < mindist)
			{
				mindist = dist;
				MIN = C;
			}
			A = B;
		}

		return MIN;
	}
	XMVECTOR SplineComponent::TraceSplinePlane(const XMVECTOR& ORIGIN, const XMVECTOR& DIRECTION, int steps) const
	{
		if (spline_node_transforms.empty())
			return XMVectorZero();
		if (spline_node_transforms.size() == 1)
			return XMVectorZero();

		steps *= (int)spline_node_transforms.size();
		float mindist = FLT_MAX;
		XMVECTOR MIN = XMVectorZero();
		for (int i = 0; i < steps; ++i)
		{
			const float t = float(i) / float(steps - 1);
			const XMMATRIX M = EvaluateSplineAt(t);
			const XMVECTOR P = wi::math::GetPosition(M);
			const XMVECTOR N = wi::math::GetUp(M);
			const XMVECTOR PLANE = XMPlaneFromPointNormal(P, N);
			const XMVECTOR I = XMPlaneIntersectLine(PLANE, ORIGIN, ORIGIN + DIRECTION * 100000);
			const float dist = wi::math::Distance(P, I);
			if (dist < mindist)
			{
				mindist = dist;
				MIN = I;
			}
		}

		return MIN;
	}
	AABB SplineComponent::ComputeAABB(int steps) const
	{
		AABB ret;
		float rangemod = width;
		if (terrain_modifier_amount > 0)
		{
			rangemod /= sqr(terrain_modifier_amount); // sqr is used to match with distance falloff used in terrain generation
		}
		steps *= (int)spline_node_transforms.size();
		for (int i = 0; i < steps; ++i)
		{
			const float t = float(i) / float(steps - 1);
			const XMMATRIX M = EvaluateSplineAt(t);
			const float nodewidth = XMVectorGetX(XMVector3Length(wi::math::GetRight(M)));
			const float range = nodewidth * rangemod;
			const XMVECTOR P = wi::math::GetPosition(M);
			const XMVECTOR R = XMVector3Normalize(wi::math::GetRight(M)) * range;
			const XMVECTOR N = XMVector3Normalize(wi::math::GetUp(M)) * range;
			const XMVECTOR F = XMVector3Normalize(wi::math::GetForward(M)) * range;
			ret.AddPoint(P - R);
			ret.AddPoint(P + R);
			ret.AddPoint(P - N);
			ret.AddPoint(P + N);
			ret.AddPoint(P + F);
			ret.AddPoint(P - F);
		}
		return ret;
	}
	void SplineComponent::PrecomputeSplineNodeDistances()
	{
		if (spline_node_transforms.empty())
			return;
		precomputed_node_distances.resize(spline_node_transforms.size());
		int cnt = (int)spline_node_transforms.size();
		int first = 0;
		int second = 1;
		int beforelast = cnt - 1;
		if (IsLooped())
		{
			first = cnt - 1;
			second = first + 1;
			beforelast++;
		}

		precomputed_total_distance = 0;
		for (int i = 0; i < beforelast; ++i)
		{
			const XMFLOAT3& pos0 = spline_node_transforms[(i + first) % cnt].translation_local;
			const XMFLOAT3& pos1 = spline_node_transforms[(i + second) % cnt].translation_local;
			const float distance = wi::math::Distance(pos0, pos1);
			precomputed_total_distance += distance;
			precomputed_node_distances[i] = distance;
		}
	}
	void SplineComponent::PrecomputeSplineBounds(int subdivision)
	{
		if (spline_node_entities.size() < 2)
		{
			precomputed_obbs.clear();
			precomputed_aabbs.clear();
		}
		else
		{
			float rangemod = width;
			if (terrain_modifier_amount > 0)
			{
				rangemod /= sqr(terrain_modifier_amount); // sqr is used to match with distance falloff used in terrain generation
			}
			const size_t count = (spline_node_entities.size() - 1) * subdivision;
			precomputed_obbs.resize(count);
			precomputed_aabbs.resize(count);
			const XMVECTOR XAXIS = XMVectorSet(1, 0, 0, 0);
			for (size_t i = 0; i < count; ++i)
			{
				const float t0 = float(i) / count;
				const float t1 = float(i + 1) / count;
				const XMMATRIX M0 = EvaluateSplineAt(t0);
				const XMMATRIX M1 = EvaluateSplineAt(t1);
				const XMVECTOR P0 = wi::math::GetPosition(M0);
				const XMVECTOR P1 = wi::math::GetPosition(M1);
				const XMVECTOR C = XMVectorLerp(P0, P1, 0.5f);
				const XMVECTOR T = XMVector3Normalize(P1 - P0);
				const XMVECTOR A = XMVector3Normalize(XMVector3Cross(XAXIS, T));
				const float angle = XMScalarACos(XMVectorGetX(XMVector3Dot(XAXIS, T)));
				const XMVECTOR Q = XMQuaternionNormalize(XMQuaternionRotationNormal(A, angle));
				BoundingOrientedBox& obb = precomputed_obbs[i];
				XMStoreFloat3(&obb.Center, C);
				obb.Extents = XMFLOAT3(wi::math::Distance(P0, P1) * 0.5f + rangemod, rangemod, rangemod);
				XMStoreFloat4(&obb.Orientation, Q);

#if 0
				// DEBUG OBB:
				static wi::SpinLock locker;
				locker.lock();
				wi::renderer::DrawBox(precomputed_obbs[i]);
				locker.unlock();
#endif

				XMFLOAT3 corners[BoundingOrientedBox::CORNER_COUNT];
				obb.GetCorners(corners);
				AABB& aabb = precomputed_aabbs[i];
				aabb = {};
				for (auto& x : corners)
				{
					aabb.AddPoint(x);
				}

#if 0
				// DEBUG AABB:
				static wi::SpinLock locker;
				locker.lock();
				wi::renderer::DrawBox(precomputed_aabbs[i]);
				locker.unlock();
#endif
			}
		}

		bvh.Build(precomputed_aabbs.data(), (uint32_t)precomputed_aabbs.size());
	}

	static AABB GetOceanExclusionPolygonBounds(const wi::vector<XMFLOAT2>& polygon)
	{
		if (polygon.size() < 3 || polygon.size() > OceanExclusionComponent::max_polygon_points)
		{
			return {};
		}
		AABB bounds;
		bounds._min.y = -1;
		bounds._max.y = 1;
		for (const XMFLOAT2& point : polygon)
		{
			if (!std::isfinite(point.x) || !std::isfinite(point.y))
			{
				return {};
			}
			bounds._min.x = std::min(bounds._min.x, point.x);
			bounds._min.z = std::min(bounds._min.z, point.y);
			bounds._max.x = std::max(bounds._max.x, point.x);
			bounds._max.z = std::max(bounds._max.z, point.y);
		}
		if (bounds._min.x == bounds._max.x || bounds._min.z == bounds._max.z)
		{
			return {};
		}
		return bounds;
	}

	void OceanExclusionComponent::UpdateTransform(const XMFLOAT4X4& world)
	{
		this->world = world;
		const XMMATRIX W = XMLoadFloat4x4(&world);
		const XMMATRIX inverse = XMMatrixInverse(nullptr, W);
		valid_transform = !XMMatrixIsNaN(inverse) && !XMMatrixIsInfinite(inverse);
		inverse_world = wi::math::IDENTITY_MATRIX;
		aabb = {};
		if (!valid_transform)
		{
			return;
		}
		XMStoreFloat4x4(&inverse_world, inverse);
		const AABB local = GetLocalAABB();
		if (local._min.x <= local._max.x)
		{
			const AABB bounds = local.transform(W);
			if (!XMVector3IsInfinite(XMLoadFloat3(&bounds._min)) && !XMVector3IsInfinite(XMLoadFloat3(&bounds._max)))
			{
				aabb = bounds;
			}
		}
	}
	wi::primitive::AABB OceanExclusionComponent::GetLocalAABB() const
	{
		switch (shape)
		{
		case Shape::Polygon:
			return GetOceanExclusionPolygonBounds(polygon);
		case Shape::Box:
		case Shape::Sphere:
		case Shape::Cylinder:
			return AABB(XMFLOAT3(-1, -1, -1), XMFLOAT3(1, 1, 1));
		}
		return {};
	}
	bool OceanExclusionComponent::IsActive() const
	{
		return !IsDisabled() && valid_transform && aabb._min.x <= aabb._max.x &&
			aabb._min.y <= aabb._max.y && aabb._min.z <= aabb._max.z &&
			(shape == Shape::Polygon ? (polygon.size() >= 3 && polygon.size() <= max_polygon_points) :
				(shape == Shape::Box || shape == Shape::Sphere || shape == Shape::Cylinder));
	}
	bool OceanExclusionComponent::ContainsLocal(const XMFLOAT3& localPosition) const
	{
		// Keep in sync with ocean_exclusion_check() in shaders/oceanHF.hlsli.
		const XMFLOAT3& L = localPosition;
		if (!(std::abs(L.y) <= 1))
		{
			return false; // every shape is bounded on the local Y axis
		}
		switch (shape)
		{
		case Shape::Box:
			return std::abs(L.x) <= 1 && std::abs(L.z) <= 1;
		case Shape::Sphere:
			return L.x * L.x + L.y * L.y + L.z * L.z <= 1;
		case Shape::Cylinder:
			return L.x * L.x + L.z * L.z <= 1;
		case Shape::Polygon:
			{
				if (polygon.size() < 3 || polygon.size() > max_polygon_points)
				{
					return false;
				}
				// Even-odd rule: count the outline edges that are crossed by a ray from the point towards +X
				bool inside = false;
				XMFLOAT2 a = polygon.back();
				for (const XMFLOAT2& b : polygon)
				{
					if ((a.y > L.z) != (b.y > L.z) && L.x < (b.x - a.x) * (L.z - a.y) / (b.y - a.y) + a.x)
					{
						inside = !inside;
					}
					a = b;
				}
				return inside;
			}
		}
		return false;
	}
	bool OceanExclusionComponent::Contains(const XMFLOAT3& worldPosition) const
	{
		if (!IsActive() || !aabb.intersects(worldPosition))
		{
			return false;
		}
		XMFLOAT3 localPosition;
		XMStoreFloat3(&localPosition, XMVector3Transform(XMLoadFloat3(&worldPosition), XMLoadFloat4x4(&inverse_world)));
		return ContainsLocal(localPosition);
	}
	bool OceanExclusionComponent::SetPolygon(wi::vector<XMFLOAT2> outline)
	{
		const AABB local = GetOceanExclusionPolygonBounds(outline);
		if (local._min.x > local._max.x)
		{
			return false;
		}
		shape = Shape::Polygon;
		polygon = std::move(outline);
		UpdateTransform(world); // the bounds depend on the outline
		return true;
	}
	bool OceanExclusionComponent::SetPolygonFromWorldPoints(const XMFLOAT3* points, size_t count)
	{
		if (!valid_transform || points == nullptr || count < 3 || count > max_polygon_points)
		{
			return false;
		}
		wi::vector<XMFLOAT2> outline;
		outline.reserve(count);
		const XMMATRIX inverseW = XMLoadFloat4x4(&inverse_world);
		for (size_t i = 0; i < count; ++i)
		{
			XMFLOAT3 localPosition;
			XMStoreFloat3(&localPosition, XMVector3Transform(XMLoadFloat3(&points[i]), inverseW));
			outline.emplace_back(localPosition.x, localPosition.z);
		}
		return SetPolygon(std::move(outline));
	}
}

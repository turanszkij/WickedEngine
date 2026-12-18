#pragma once
#include "CommonInclude.h"
#include "wiVector.h"
#include "wiMath.h"
#include "wiPrimitive.h"
#include "wiGraphicsDevice.h"
#include "wiArchive.h"
#include "wiECS.h"
#include "wiScene_Decl.h"

#include <limits>
#include <algorithm>

namespace wi
{
	struct VoxelGrid
	{
		enum FLAGS
		{
			EMPTY = 0,
		};
		uint32_t _flags = EMPTY;

		XMUINT3 resolution = XMUINT3(0, 0, 0);
		XMUINT3 resolution_div4 = XMUINT3(0, 0, 0);
		XMFLOAT3 resolution_rcp = XMFLOAT3(0, 0, 0);
		wi::vector<uint64_t> voxels; // 1 array element stores 4 * 4 * 4 = 64 voxels

		XMFLOAT3 center = XMFLOAT3(0, 0, 0);
		XMFLOAT3 voxelSize = XMFLOAT3(0.25f, 0.25f, 0.25f);
		XMFLOAT3 voxelSize_rcp = XMFLOAT3(1.0f / 0.25f, 1.0f / 0.25f, 1.0f / 0.25f);

		XMFLOAT4 debug_color = XMFLOAT4(0.4f, 1, 0.2f, 0.1f); // color of voxels in debug
		XMFLOAT4 debug_color_extent = XMFLOAT4(1, 1, 0.2f, 1); // color of extent box in debug

		void init(uint32_t dimX, uint32_t dimY, uint32_t dimZ);
		void cleardata();
		void inject_triangle(XMVECTOR A, XMVECTOR B, XMVECTOR C, bool subtract = false);
		void inject_aabb(const wi::primitive::AABB& aabb, bool subtract = false);
		void inject_sphere(const wi::primitive::Sphere& sphere, bool subtract = false);
		void inject_capsule(const wi::primitive::Capsule& capsule, bool subtract = false);
		XMUINT3 world_to_coord(const XMFLOAT3& worldpos) const;
		XMINT3 world_to_coord_signed(const XMFLOAT3& worldpos) const;
		XMUINT3 world_to_coord_clamped(const XMFLOAT3& worldpos) const;
		XMFLOAT3 coord_to_world(const XMUINT3& coord) const;
		XMFLOAT3 coord_to_world(const XMINT3& coord) const;
		bool check_voxel(const XMINT3& coord) const;
		bool check_voxel(const XMUINT3& coord) const;
		bool check_voxel(const XMFLOAT3& worldpos) const;
		bool is_coord_valid(const XMUINT3& coord) const;
		bool is_coord_valid(const XMINT3& coord) const;
		void set_voxel(const XMINT3& coord, bool value);
		void set_voxel(const XMUINT3& coord, bool value);
		void set_voxel(const XMFLOAT3& worldpos, bool value);
		size_t get_memory_size() const;
		void set_voxelsize(float size);
		void set_voxelsize(const XMFLOAT3& size);
		wi::primitive::AABB get_aabb() const;
		void from_aabb(const wi::primitive::AABB& aabb);
		bool is_visible(const XMUINT3& observer, const XMUINT3& subject) const;
		bool is_visible(const XMINT3& observer, const XMINT3& subject) const;
		bool is_visible(const XMFLOAT3& observer, const XMFLOAT3& subject) const;
		bool is_visible(const XMFLOAT3& observer, const wi::primitive::AABB& subject) const;
		void add(const VoxelGrid& other);
		void subtract(const VoxelGrid& other);
		void flood_fill();
		void debugdraw(wi::graphics::CommandList cmd) const;

		inline bool IsValid() const { return !voxels.empty(); }

		template<typename F>
		static bool traverse_line(const XMINT3& start, const XMINT3& goal, F&& visit)
		{
			const int d[3] = { goal.x - start.x, goal.y - start.y, goal.z - start.z };
			int step[3];
			float tDelta[3];
			float tMax[3];
			for (int i = 0; i < 3; ++i)
			{
				step[i] = d[i] > 0 ? 1 : (d[i] < 0 ? -1 : 0);
				if (d[i] != 0)
				{
					// Line parametrized with t in [0, 1] from start center to goal center, voxel boundaries are at +-0.5:
					tDelta[i] = 1.0f / float(std::abs(d[i]));
					tMax[i] = 0.5f * tDelta[i];
				}
				else
				{
					tDelta[i] = std::numeric_limits<float>::max();
					tMax[i] = std::numeric_limits<float>::max();
				}
			}
			int c[3] = { start.x, start.y, start.z };
			const int total_steps = std::abs(d[0]) + std::abs(d[1]) + std::abs(d[2]);
			int steps_taken = 0;
			while (steps_taken < total_steps)
			{
				const float tmin = std::min(tMax[0], std::min(tMax[1], tMax[2]));
				constexpr float eps = 1e-5f;
				int axes[3];
				int axis_count = 0;
				for (int i = 0; i < 3; ++i)
				{
					if (tMax[i] <= tmin + eps)
					{
						axes[axis_count++] = i;
					}
				}
				// Visit all voxels around an edge/corner crossing (proper subsets of crossed axes):
				const int full_mask = (1 << axis_count) - 1;
				for (int mask = 1; mask < full_mask; ++mask)
				{
					int n[3] = { c[0], c[1], c[2] };
					for (int a = 0; a < axis_count; ++a)
					{
						if (mask & (1 << a))
						{
							n[axes[a]] += step[axes[a]];
						}
					}
					const XMINT3 coord = XMINT3(n[0], n[1], n[2]);
					if (coord.x == goal.x && coord.y == goal.y && coord.z == goal.z)
						continue;
					if (!visit(coord))
						return false;
				}
				for (int a = 0; a < axis_count; ++a)
				{
					c[axes[a]] += step[axes[a]];
					tMax[axes[a]] += tDelta[axes[a]];
				}
				steps_taken += axis_count;
				if (c[0] == goal.x && c[1] == goal.y && c[2] == goal.z)
					break;
				if (!visit(XMINT3(c[0], c[1], c[2])))
					return false;
			}
			return true;
		}

		void Serialize(wi::Archive& archive, wi::ecs::EntitySerializer& seri);

		inline static XMVECTOR XM_CALLCONV world_to_uvw(XMVECTOR P, XMVECTOR center, XMVECTOR resolution_rcp, XMVECTOR voxelSize_rcp)
		{
			XMVECTOR diff = (P - center) * resolution_rcp * voxelSize_rcp;
			XMVECTOR uvw = diff * XMVectorSet(0.5f, -0.5f, 0.5f, 1) + XMVectorReplicate(0.5f);
			return uvw;
		}
		inline static XMVECTOR XM_CALLCONV uvw_to_world(XMVECTOR uvw, XMVECTOR center, XMVECTOR resolution, XMVECTOR voxelSize)
		{
			XMVECTOR P = uvw * 2 - XMVectorReplicate(1);
			P *= XMVectorSet(1, -1, 1, 1);
			P *= voxelSize;
			P *= resolution;
			P += center;
			return P;
		}

		// Create a polygon mesh from the voxel grid:
		//	navscene	: optimize for navigation in this scene
		void create_mesh(
			wi::vector<uint32_t>& indices,
			wi::vector<XMFLOAT3>& vertices,
			bool simplify,
			const wi::scene::Scene* navscene = nullptr
		);

//#define DEBUG_VOXEL_OCCLUSION
#ifdef DEBUG_VOXEL_OCCLUSION
		mutable wi::vector<XMUINT3> debug_subject_coords;
		mutable wi::vector<XMUINT3> debug_visible_coords;
		mutable wi::vector<XMUINT3> debug_occluded_coords;
#endif // DEBUG_VOXEL_OCCLUSION
	};

}

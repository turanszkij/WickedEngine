#pragma once
#include "CommonInclude.h"
#include "wiUnorderedMap.h"
#include "wiVector.h"
#include "wiVoxelGrid.h"
#include "wiGraphicsDevice.h"
#include "wiPrimitive.h"

#include <queue>

namespace wi
{
	struct PathQuery
	{
		static constexpr uint32_t max_resolution = 0xFFFF; // coordinates are stored in 16 bits, 0xFFFF is reserved for invalid

		struct Node
		{
			uint16_t x = 0xFFFF;
			uint16_t y = 0xFFFF;
			uint16_t z = 0xFFFF;
			uint32_t cost = 0;
			uint32_t cost_so_far = 0;
			constexpr XMUINT3 coord() const
			{
				return XMUINT3(x, y, z);
			}
			static constexpr Node create(XMUINT3 coord)
			{
				Node node = {};
				node.x = uint16_t(coord.x);
				node.y = uint16_t(coord.y);
				node.z = uint16_t(coord.z);
				return node;
			}
			static constexpr Node invalid()
			{
				return {}; // 0xFFFF coordinates, can't collide with a valid coordinate
			}
			constexpr uint64_t key() const { return uint64_t(uint64_t(x) | (uint64_t(y) << 16ull) | (uint64_t(z) << 32ull)); }
			// priority_queue ordering: lower cost first, on equal cost prefer the node that is closer to the goal (larger cost_so_far)
			constexpr bool operator>(const Node& other) const { return cost > other.cost || (cost == other.cost && cost_so_far < other.cost_so_far); }
			constexpr bool operator<(const Node& other) const { return other > *this; }
			constexpr operator uint64_t() const { return key(); } // for unordered_map
		};
		struct NodeRecord
		{
			uint64_t came_from = Node::invalid().key();
			uint32_t cost_so_far = 0;
		};

		std::priority_queue<Node, wi::vector<Node>, std::greater<Node>> frontier;
		wi::unordered_map<uint64_t, NodeRecord> visited;
		wi::vector<XMFLOAT3> result_path_goal_to_start;
		wi::vector<XMFLOAT3> result_path_goal_to_start_simplified;
		XMFLOAT3 process_startpos = XMFLOAT3(0, 0, 0);
		bool flying = false; // if set to true, it will switch to navigating on empty voxels
		int agent_height = 1; // keep away from vertical obstacles by this many voxels
		int agent_width = 0; // keep away from horizontal obstacles by this many voxels
		uint32_t max_expansions = 0; // maximum number of nodes that will be expanded by the search before giving up, 0 = unlimited

		// Find the path between startpos and goalpos in the voxel grid:
		void process(
			const XMFLOAT3& startpos,
			const XMFLOAT3& goalpos,
			const wi::VoxelGrid& voxelgrid
		);

		bool is_succesful() const;

		// Search for a cover location that can hide the subject from observer.
		//	observer:		location to hide from
		//	subject:		location of who wants to hide
		//	direction:		subject's search direction
		//	max_distance:	maximum search distance
		//	voxelgrid:		voxel grid to perform the search in
		//	returns whether a suitable cover was found or not
		bool search_cover(
			const XMFLOAT3& observer,
			const XMFLOAT3& subject,
			const XMFLOAT3& direction,
			float max_distance,
			const wi::VoxelGrid& voxelgrid
		);

		// Gets the next upcoming waypoint between start and goal that was used in process():
		XMFLOAT3 get_next_waypoint() const;

		// Gets the number of resulting waypoints
		size_t get_waypoint_count() const;

		// Gets the result waypoint at specified index (direction: start -> goal)
		XMFLOAT3 get_waypoint(size_t index) const;

		XMFLOAT3 get_goal() const;

		bool is_voxel_valid(const VoxelGrid& voxelgrid, XMUINT3 coord) const;

		// Checks whether moving from coord by the (dx, dy, dz) offset (each in [-1, 1]) is allowed without cutting corners
		bool is_move_allowed(const VoxelGrid& voxelgrid, XMUINT3 coord, int dx, int dy, int dz) const;

		// Checks whether a straight line between two voxels can be walked (or flown) without hitting obstacles
		bool is_line_traversable(const VoxelGrid& voxelgrid, XMUINT3 start, XMUINT3 goal) const;

		bool debug_voxels = true;
		XMFLOAT3 debugvoxelsize = XMFLOAT3(0, 0, 0);
		XMFLOAT3 debugstartnode = XMFLOAT3(0, 0, 0);
		XMFLOAT3 debuggoalnode = XMFLOAT3(0, 0, 0);
		bool debug_waypoints = false; // if true, waypoint voxels will be drawn. Blue = waypoint, Pink = simplified waypoint
		void debugdraw(const XMFLOAT4X4& ViewProjection, wi::graphics::CommandList cmd) const;
	};
}

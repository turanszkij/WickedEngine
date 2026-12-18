#include "wiPathQuery.h"
#include "wiRenderer.h"
#include "wiEventHandler.h"
#include "wiProfiler.h"
#include "wiPrimitive.h"
#include "wiTimer.h"

#include <climits>

using namespace wi::graphics;
using namespace wi::primitive;

namespace wi
{

	namespace PathQuery_internal
	{
		static constexpr uint32_t step_costs[] = { 0, 10, 14, 17 };
		inline uint32_t heuristic(XMUINT3 a, XMUINT3 b)
		{
			uint32_t d[3] = {
				uint32_t(std::abs(int(a.x) - int(b.x))),
				uint32_t(std::abs(int(a.y) - int(b.y))),
				uint32_t(std::abs(int(a.z) - int(b.z))),
			};
			// sort descending:
			if (d[0] < d[1]) std::swap(d[0], d[1]);
			if (d[1] < d[2]) std::swap(d[1], d[2]);
			if (d[0] < d[1]) std::swap(d[0], d[1]);
			return step_costs[3] * d[2] + step_costs[2] * (d[1] - d[2]) + step_costs[1] * (d[0] - d[1]);
		}
	}

	void PathQuery::process(
		const XMFLOAT3& startpos,
		const XMFLOAT3& goalpos,
		const wi::VoxelGrid& voxelgrid
	)
	{
		using namespace PathQuery_internal;

		frontier = {};
		visited.clear();
		result_path_goal_to_start.clear();
		result_path_goal_to_start_simplified.clear();
		process_startpos = startpos;
		debugvoxelsize = voxelgrid.voxelSize;

		if (!voxelgrid.IsValid())
			return;
		if (voxelgrid.resolution.x >= max_resolution || voxelgrid.resolution.y >= max_resolution || voxelgrid.resolution.z >= max_resolution)
		{
			assert(0); // voxel grid resolution is too large for path finding
			return;
		}

		// Start and goal are clamped inside the voxel grid:
		Node start = Node::create(voxelgrid.world_to_coord_clamped(startpos));
		Node goal = Node::create(voxelgrid.world_to_coord_clamped(goalpos));
		debugstartnode = voxelgrid.coord_to_world(start.coord());
		debuggoalnode = voxelgrid.coord_to_world(goal.coord());

		if (!is_voxel_valid(voxelgrid, goal.coord()))
		{
			// If goal is unreachable because it is not a valid voxel, check immediate neighborhood:
			//	This works better than abandoning when goal happens to be in an invalid voxel because
			//	that happens often because mismatching voxel resolution from real geometry
			const int allow_width = agent_width + 1;
			const int allow_height = agent_height + 1;
			int best_distance = INT_MAX;
			XMUINT3 best_coord = {};
			for (int x = -allow_width; x <= allow_width; ++x)
			{
				for (int y = -allow_height; y <= allow_height; ++y)
				{
					for (int z = -allow_width; z <= allow_width; ++z)
					{
						const int distance = x * x + y * y + z * z;
						if (distance == 0 || distance >= best_distance)
							continue;
						XMUINT3 neighbor_coord = XMUINT3(uint32_t(goal.x + x), uint32_t(goal.y + y), uint32_t(goal.z + z));
						if (is_voxel_valid(voxelgrid, neighbor_coord))
						{
							best_distance = distance;
							best_coord = neighbor_coord;
						}
					}
				}
			}
			if (best_distance == INT_MAX)
			{
				// if neighborhood was not valid at all, then abandon the search:
				return;
			}
			goal = Node::create(best_coord);
			debuggoalnode = voxelgrid.coord_to_world(goal.coord());
		}

		// A* explanation at: https://www.redblobgames.com/pathfinding/a-star/introduction.html
		const XMUINT3 goal_coord = goal.coord();
		start.cost_so_far = 0;
		start.cost = heuristic(start.coord(), goal_coord);
		frontier.push(start);
		visited[start.key()] = NodeRecord{ Node::invalid().key(), 0 };

		bool goal_reached = false;
		uint32_t expansions = 0;
		while (!frontier.empty())
		{
			const Node current = frontier.top();
			frontier.pop();

			// Skip stale queue entries (a cheaper path to this node was already found and pushed):
			if (visited[current.key()].cost_so_far < current.cost_so_far)
				continue;

			if (current.key() == goal.key())
			{
				goal_reached = true;
				break;
			}

			if (max_expansions > 0 && ++expansions > max_expansions)
				break; // give up

			const XMUINT3 coord = current.coord();

			// Allow diagonal traversal:
			for (int x = -1; x <= 1; ++x)
			{
				for (int y = -1; y <= 1; ++y)
				{
					for (int z = -1; z <= 1; ++z)
					{
						const int changed_axes = (x != 0) + (y != 0) + (z != 0);
						if (changed_axes == 0)
							continue;
						const XMUINT3 neighbor_coord = XMUINT3(uint32_t(coord.x + x), uint32_t(coord.y + y), uint32_t(coord.z + z));
						if (!is_voxel_valid(voxelgrid, neighbor_coord))
							continue;
						if (!is_move_allowed(voxelgrid, coord, x, y, z))
							continue;
						Node next = Node::create(neighbor_coord);
						const uint32_t new_cost = current.cost_so_far + step_costs[changed_axes];
						auto it = visited.find(next.key());
						if (it == visited.end() || new_cost < it->second.cost_so_far)
						{
							visited[next.key()] = NodeRecord{ current.key(), new_cost };
							next.cost_so_far = new_cost;
							next.cost = new_cost + heuristic(neighbor_coord, goal_coord);
							frontier.push(next);
						}
					}
				}
			}
		}
		frontier = {}; // free memory

		if (!goal_reached)
			return;

		// Reconstruct path from goal to start (start included):
		wi::vector<XMUINT3> path_coords;
		uint64_t current = goal.key();
		while (current != Node::invalid().key())
		{
			const XMUINT3 coord = XMUINT3(uint32_t(current & 0xFFFF), uint32_t((current >> 16ull) & 0xFFFF), uint32_t((current >> 32ull) & 0xFFFF));
			path_coords.push_back(coord);
			result_path_goal_to_start.push_back(voxelgrid.coord_to_world(coord));
			current = visited[current].came_from;
		}

		// Simplification:
		if (!path_coords.empty())
		{
			// first waypoint will always need to be in the simplified path:
			result_path_goal_to_start_simplified.push_back(result_path_goal_to_start[0]);

			for (size_t i = 0; i < path_coords.size() - 1;)
			{
				// If no line test was successful, then the next will be inserted.
				//	We don't check for this as this is definitely traversible from previous node
				size_t next_candidate = i + 1;

				// Line tests will be performed further down from next node:
				for (size_t j = next_candidate + 1; j < path_coords.size(); ++j)
				{
					if (is_line_traversable(voxelgrid, path_coords[i], path_coords[j]))
					{
						// if traversable from current, this is accepted as a good next candidate:
						next_candidate = j;
					}
					else
					{
						// if not traversable from current we abandon testing anything further:
						break;
					}
				}

				// Always insert the next best candidate node to the simplified path:
				result_path_goal_to_start_simplified.push_back(result_path_goal_to_start[next_candidate]);
				i = next_candidate; // the next candidate will be the current node of the next iteration
			}
		}
	}

	bool PathQuery::search_cover(
		const XMFLOAT3& observer,
		const XMFLOAT3& subject,
		const XMFLOAT3& direction,
		float max_distance,
		const wi::VoxelGrid& voxelgrid
	)
	{
		if (!voxelgrid.IsValid())
			return false;

		XMFLOAT3 goal_world;
		XMStoreFloat3(&goal_world, XMLoadFloat3(&subject) + XMLoadFloat3(&direction) * max_distance);

		const XMINT3 start = voxelgrid.world_to_coord_signed(subject);
		XMINT3 goal = voxelgrid.world_to_coord_signed(goal_world);
		if (!flying)
		{
			goal.y = start.y; // grounded search is horizontal, the ground height is searched for every candidate
		}

		XMFLOAT3 observer_point = observer;
		if (!flying)
		{
			// place visibility start check above ground if not flying
			observer_point.y += voxelgrid.voxelSize.y * 2;
		}

		auto is_cover = [&](const XMUINT3& coord) {
			XMUINT3 visibility_coord = coord;
			if (visibility_coord.y > 0 && !flying)
			{
				// place visibility end check above ground if not flying
				visibility_coord.y -= 1;
			}
			XMFLOAT3 center = voxelgrid.coord_to_world(visibility_coord);
			float width = agent_width * voxelgrid.voxelSize.x * 2;
			float height = agent_height * voxelgrid.voxelSize.y * 2;
			AABB subject_aabb(XMFLOAT3(center.x - width, center.y, center.z - width), XMFLOAT3(center.x + width, center.y + height, center.z + width));
			if (voxelgrid.is_visible(observer_point, subject_aabb))
				return false;
			process(subject, voxelgrid.coord_to_world(coord), voxelgrid);
			return is_succesful();
		};

		auto try_candidate = [&](const XMINT3& candidate) {
			if (flying)
			{
				const XMUINT3 coord = XMUINT3(uint32_t(candidate.x), uint32_t(candidate.y), uint32_t(candidate.z));
				if (!is_voxel_valid(voxelgrid, coord))
					return false;
				return is_cover(coord);
			}
			// Grounded: find the closest ground voxel vertically in the candidate column:
			const int vertical_range = std::max(2, agent_height);
			for (int i = 0; i <= vertical_range * 2; ++i)
			{
				const int offset = (i & 1) ? -((i + 1) / 2) : (i / 2); // 0, -1, 1, -2, 2, ...
				const XMUINT3 coord = XMUINT3(uint32_t(candidate.x), uint32_t(candidate.y + offset), uint32_t(candidate.z));
				if (is_voxel_valid(voxelgrid, coord))
				{
					return is_cover(coord);
				}
			}
			return false;
		};

		bool found = false;
		VoxelGrid::traverse_line(start, goal, [&](const XMINT3& candidate) {
			if (try_candidate(candidate))
			{
				found = true;
				return false; // stop
			}
			return true; // continue
		});
		if (!found && (goal.x != start.x || goal.y != start.y || goal.z != start.z))
		{
			found = try_candidate(goal);
		}
		return found;
	}

	bool PathQuery::is_succesful() const
	{
		return !result_path_goal_to_start.empty();
	}

	XMFLOAT3 PathQuery::get_next_waypoint() const
	{
		const wi::vector<XMFLOAT3>& results = result_path_goal_to_start_simplified.empty() ? result_path_goal_to_start : result_path_goal_to_start_simplified;
		if (results.size() < 2)
			return process_startpos;
		return results[results.size() - 2];
	}

	size_t PathQuery::get_waypoint_count() const
	{
		const wi::vector<XMFLOAT3>& results = result_path_goal_to_start_simplified.empty() ? result_path_goal_to_start : result_path_goal_to_start_simplified;
		return results.size();
	}

	XMFLOAT3 PathQuery::get_waypoint(size_t index) const
	{
		const wi::vector<XMFLOAT3>& results = result_path_goal_to_start_simplified.empty() ? result_path_goal_to_start : result_path_goal_to_start_simplified;
		if (results.size() <= index)
			return process_startpos;
		return results[results.size() - 1 - index]; // return results in direction: start -> goal
	}

	XMFLOAT3 PathQuery::get_goal() const
	{
		const wi::vector<XMFLOAT3>& results = result_path_goal_to_start_simplified.empty() ? result_path_goal_to_start : result_path_goal_to_start_simplified;
		if (results.empty())
			return process_startpos;
		return results.front();
	}

	bool PathQuery::is_voxel_valid(const VoxelGrid& voxelgrid, XMUINT3 coord) const
	{
		if (flying)
		{
			// Flying checks:

			// Center voxel must be within voxel grid:
			if (!voxelgrid.is_coord_valid(coord))
				return false;

			// Neighbor voxels around center must be empty according to agent width and height:
			for (int x = -agent_width; x <= agent_width; ++x)
			{
				for (int z = -agent_width; z <= agent_width; ++z)
				{
					for (int y = 0; y < agent_height; ++y)
					{
						XMUINT3 neighbor_coord = XMUINT3(uint32_t(coord.x + x), uint32_t(coord.y - y), uint32_t(coord.z + z));
						if (voxelgrid.check_voxel(neighbor_coord))
							return false;
					}
				}
			}
		}
		else
		{
			// Grounded checks:

			// Center voxel must be ground (valid):
			if (!voxelgrid.check_voxel(coord))
				return false;

			// Neighbor voxels above center must be empty according to agent width and height:
			for (int x = -agent_width; x <= agent_width; ++x)
			{
				for (int z = -agent_width; z <= agent_width; ++z)
				{
					for (int y = 0; y < 0 + agent_height; ++y)
					{
						// Note that we check above ground only (-1 on Y)!
						XMUINT3 neighbor_coord = XMUINT3(uint32_t(coord.x + x), uint32_t(coord.y - y - 1), uint32_t(coord.z + z));
						if (voxelgrid.check_voxel(neighbor_coord))
							return false;
					}
				}
			}
		}
		return true;
	}

	bool PathQuery::is_move_allowed(const VoxelGrid& voxelgrid, XMUINT3 coord, int dx, int dy, int dz) const
	{
		if (flying)
		{
			// All the voxels that the diagonal move touches must be traversable (proper subsets of the move axes):
			const int d[3] = { dx, dy, dz };
			int axes[3];
			int axis_count = 0;
			for (int i = 0; i < 3; ++i)
			{
				if (d[i] != 0)
				{
					axes[axis_count++] = i;
				}
			}
			const int full_mask = (1 << axis_count) - 1;
			for (int mask = 1; mask < full_mask; ++mask)
			{
				int o[3] = {};
				for (int a = 0; a < axis_count; ++a)
				{
					if (mask & (1 << a))
					{
						o[axes[a]] = d[axes[a]];
					}
				}
				if (!is_voxel_valid(voxelgrid, XMUINT3(uint32_t(coord.x + o[0]), uint32_t(coord.y + o[1]), uint32_t(coord.z + o[2]))))
					return false;
			}
			return true;
		}

		// Grounded: horizontal diagonal moves must not cut corners, so both horizontal side cells must be walkable
		//	either on the current height or the destination height (to support diagonal moves on stairs and slopes)
		if (dx != 0 && dz != 0)
		{
			auto side_walkable = [&](int ox, int oz) {
				const uint32_t sx = uint32_t(coord.x + ox);
				const uint32_t sz = uint32_t(coord.z + oz);
				return
					is_voxel_valid(voxelgrid, XMUINT3(sx, coord.y, sz)) ||
					(dy != 0 && is_voxel_valid(voxelgrid, XMUINT3(sx, uint32_t(coord.y + dy), sz)));
			};
			if (!side_walkable(dx, 0) || !side_walkable(0, dz))
				return false;
		}
		return true;
	}

	bool PathQuery::is_line_traversable(const VoxelGrid& voxelgrid, XMUINT3 start, XMUINT3 goal) const
	{
		return VoxelGrid::traverse_line(
			XMINT3(int(start.x), int(start.y), int(start.z)),
			XMINT3(int(goal.x), int(goal.y), int(goal.z)),
			[&](const XMINT3& c) {
				const XMUINT3 coord = XMUINT3(uint32_t(c.x), uint32_t(c.y), uint32_t(c.z));
				if (is_voxel_valid(voxelgrid, coord))
					return true;
				if (!flying)
				{
					// Grounded: the line can go over 1 voxel height differences that are walkable by single steps
					if (is_voxel_valid(voxelgrid, XMUINT3(coord.x, coord.y - 1, coord.z)))
						return true;
					if (is_voxel_valid(voxelgrid, XMUINT3(coord.x, coord.y + 1, coord.z)))
						return true;
				}
				return false;
			}
		);
	}

	namespace PathQuery_internal
	{
		PipelineState pso_curve;
		PipelineState pso_waypoint;
		static void LoadShaders()
		{
			PipelineStateDesc desc;
			desc.vs = wi::renderer::GetShader(wi::enums::VSTYPE_VERTEXCOLOR);
			desc.ps = wi::renderer::GetShader(wi::enums::PSTYPE_VERTEXCOLOR);
			desc.il = wi::renderer::GetInputLayout(wi::enums::ILTYPE_VERTEXCOLOR);
			desc.dss = wi::renderer::GetDepthStencilState(wi::enums::DSSTYPE_DEPTHREAD);
			desc.rs = wi::renderer::GetRasterizerState(wi::enums::RSTYPE_DOUBLESIDED);
			desc.bs = wi::renderer::GetBlendState(wi::enums::BSTYPE_TRANSPARENT);
			desc.pt = PrimitiveTopology::TRIANGLESTRIP;

			GraphicsDevice* device = GetDevice();
			device->CreatePipelineState(&desc, &pso_curve);

			desc.rs = wi::renderer::GetRasterizerState(wi::enums::RSTYPE_FRONT);
			desc.bs = wi::renderer::GetBlendState(wi::enums::BSTYPE_ADDITIVE);
			desc.pt = PrimitiveTopology::TRIANGLELIST;
			device->CreatePipelineState(&desc, &pso_waypoint);
		}
	}
	using namespace PathQuery_internal;

	void PathQuery::debugdraw(const XMFLOAT4X4& ViewProjection, CommandList cmd) const
	{
		const wi::vector<XMFLOAT3>& results = result_path_goal_to_start_simplified.empty() ? result_path_goal_to_start : result_path_goal_to_start_simplified;

		static bool shaders_loaded = false;
		if (!shaders_loaded)
		{
			shaders_loaded = true;
			static wi::eventhandler::Handle handle = wi::eventhandler::Subscribe(wi::eventhandler::EVENT_RELOAD_SHADERS, [](uint64_t userdata) { LoadShaders(); });
			LoadShaders();
		}

		struct Vertex
		{
			XMFLOAT4 position;
			XMFLOAT4 color;
		};

		GraphicsDevice* device = GetDevice();
		device->EventBegin("PathQuery::debugdraw", cmd);

		MiscCB sb;
		sb.g_xTransform = ViewProjection;
		sb.g_xColor = XMFLOAT4(1, 1, 1, 1);
		device->BindDynamicConstantBuffer(sb, CBSLOT_RENDERER_MISC, cmd);

		if (debug_voxels)
		{
			static constexpr Vertex cubeVerts[] = {
				{XMFLOAT4(-1,1,1,1),   XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(-1,-1,1,1),  XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(-1,-1,-1,1), XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(1,1,1,1),	XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(1,-1,1,1),   XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(-1,-1,1,1),  XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(1,1,-1,1),   XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(1,-1,-1,1),  XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(1,-1,1,1),   XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(-1,1,-1,1),  XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(-1,-1,-1,1), XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(1,-1,-1,1),  XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(-1,-1,1,1),  XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(1,-1,1,1),   XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(1,-1,-1,1),  XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(1,1,1,1),	XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(-1,1,1,1),   XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(-1,1,-1,1),  XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(-1,1,-1,1),  XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(-1,1,1,1),   XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(-1,-1,-1,1), XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(-1,1,1,1),   XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(1,1,1,1),	XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(-1,-1,1,1),  XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(1,1,1,1),	XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(1,1,-1,1),   XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(1,-1,1,1),   XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(1,1,-1,1),   XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(-1,1,-1,1),  XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(1,-1,-1,1),  XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(-1,-1,-1,1), XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(-1,-1,1,1),  XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(1,-1,-1,1),  XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(1,1,-1,1),   XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(1,1,1,1),	XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(-1,1,-1,1),  XMFLOAT4(1,1,1,1)},
			};

			if (results.size() >= 2)
			{
				// Waypoint cubes:
				size_t numVoxels = result_path_goal_to_start_simplified.size() + result_path_goal_to_start.size();
				auto mem = device->AllocateGPU(sizeof(cubeVerts) * numVoxels, cmd);

				const XMVECTOR VOXELSIZE = XMLoadFloat3(&debugvoxelsize);

				size_t dst_offset = 0;
				for (size_t i = 0; i < numVoxels; ++i)
				{
					const wi::vector<XMFLOAT3>& srcarray = i < result_path_goal_to_start.size() ? result_path_goal_to_start : result_path_goal_to_start_simplified;
					const size_t idx = i < result_path_goal_to_start.size() ? i : (i - result_path_goal_to_start.size());
					const XMFLOAT4 color = i < result_path_goal_to_start.size() ? XMFLOAT4(0, 0, 1, 1) : XMFLOAT4(1, 0, 0, 1);

					const XMVECTOR P = XMLoadFloat3(srcarray.data() + idx);

					Vertex verts[arraysize(cubeVerts)];
					std::memcpy(verts, cubeVerts, sizeof(cubeVerts));
					for (auto& v : verts)
					{
						XMVECTOR C = XMLoadFloat4(&v.position);
						C *= VOXELSIZE;
						C += P;
						C = XMVectorSetW(C, 1);
						XMStoreFloat4(&v.position, C);
						v.color = color;
					}
					std::memcpy((uint8_t*)mem.data + dst_offset, verts, sizeof(verts));
					dst_offset += sizeof(verts);
				}

				device->BindPipelineState(&pso_waypoint, cmd);

				const GPUBuffer* vbs[] = {
					&mem.buffer,
				};
				const uint32_t strides[] = {
					sizeof(Vertex),
				};
				const uint64_t offsets[] = {
					mem.offset,
				};
				device->BindVertexBuffers(vbs, 0, arraysize(vbs), strides, offsets, cmd);

				device->Draw(uint32_t(arraysize(cubeVerts) * numVoxels), 0, cmd);
			}
			else
			{
				// Start and goal positions:
				const size_t numVoxels = 2;
				auto mem = device->AllocateGPU(sizeof(cubeVerts) * numVoxels, cmd);

				const XMVECTOR VOXELSIZE = XMLoadFloat3(&debugvoxelsize);

				size_t dst_offset = 0;
				{
					XMVECTOR P = XMLoadFloat3(&debugstartnode);
					Vertex verts[arraysize(cubeVerts)];
					std::memcpy(verts, cubeVerts, sizeof(cubeVerts));
					for (auto& v : verts)
					{
						XMVECTOR C = XMLoadFloat4(&v.position);
						C *= VOXELSIZE;
						C += P;
						C = XMVectorSetW(C, 1);
						XMStoreFloat4(&v.position, C);
						v.color = XMFLOAT4(1, 0, 0, 1);
					}
					std::memcpy((uint8_t*)mem.data + dst_offset, verts, sizeof(verts));
					dst_offset += sizeof(verts);
				}
				{
					XMVECTOR P = XMLoadFloat3(&debuggoalnode);
					Vertex verts[arraysize(cubeVerts)];
					std::memcpy(verts, cubeVerts, sizeof(cubeVerts));
					for (auto& v : verts)
					{
						XMVECTOR C = XMLoadFloat4(&v.position);
						C *= VOXELSIZE;
						C += P;
						C = XMVectorSetW(C, 1);
						XMStoreFloat4(&v.position, C);
						v.color = XMFLOAT4(1, 0, 0, 1);
					}
					std::memcpy((uint8_t*)mem.data + dst_offset, verts, sizeof(verts));
					dst_offset += sizeof(verts);
				}

				device->BindPipelineState(&pso_waypoint, cmd);

				const GPUBuffer* vbs[] = {
					&mem.buffer,
				};
				const uint32_t strides[] = {
					sizeof(Vertex),
				};
				const uint64_t offsets[] = {
					mem.offset,
				};
				device->BindVertexBuffers(vbs, 0, arraysize(vbs), strides, offsets, cmd);

				device->Draw(uint32_t(arraysize(cubeVerts) * numVoxels), 0, cmd);
			}
		}

		// Curve:
		bool curve_valid = false;
		for (auto& waypoint : results)
		{
			if (std::abs(waypoint.x - results[0].x) > debugvoxelsize.x || std::abs(waypoint.z - results[0].z) > debugvoxelsize.z)
			{
				curve_valid = true;
				break;
			}
		}
		if (curve_valid)
		{
			static uint32_t resolution = 100;
			const float resolution_rcp = 1.0f / resolution;
			uint32_t numSegments = uint32_t(results.size()) * resolution;
			uint32_t numVertices = numSegments * 2;

			auto mem = device->AllocateGPU(sizeof(Vertex) * numVertices, cmd);

			const float width = std::max(debugvoxelsize.x, debugvoxelsize.z) * 0.2f;
			static wi::Timer animation_timer;
			const float debugtimer = float(animation_timer.elapsed_seconds() * 10.0);
			float segmenti = 0;
			static float gradientsize = 5.0f / resolution;
			static XMFLOAT4 color0 = wi::Color(10, 10, 20, 255);
			static XMFLOAT4 color1 = wi::Color(70, 150, 170, 255);
			static float curve_tension = 0.5f;

			const XMVECTOR topalign = XMVectorSet(0, flying ? 0 : debugvoxelsize.y, 0, 0); // align line to top of voxels (if not flying)

			numVertices = 0;
			Vertex* vertices = (Vertex*)mem.data;
			int count = (int)results.size();
			for (int i = 0; i < count; ++i)
			{
				XMVECTOR P0 = XMLoadFloat3(&results[std::max(0, std::min(i - 1, count - 1))]);
				XMVECTOR P1 = XMLoadFloat3(&results[std::max(0, std::min(i, count - 1))]);
				XMVECTOR P2 = XMLoadFloat3(&results[std::max(0, std::min(i + 1, count - 1))]);
				XMVECTOR P3 = XMLoadFloat3(&results[std::max(0, std::min(i + 2, count - 1))]);

				if (i == 0)
				{
					// when P0 == P1, centripetal catmull doesn't work, so we have to do a dummy control point
					P0 += P1 - P2;
				}
				if (i >= count - 2)
				{
					// when P2 == P3, centripetal catmull doesn't work, so we have to do a dummy control point
					P3 += P2 - P1;
				}

				bool cap = i == (count - 1);
				uint32_t segment_resolution = cap ? 1 : resolution;

				for (uint32_t j = 0; j < segment_resolution; ++j)
				{
					float t = float(j) / float(segment_resolution);

#if 1
					XMVECTOR P = cap ? XMVectorLerp(P1, P2, t) : wi::math::CatmullRomCentripetal(P0, P1, P2, P3, t, curve_tension);
					XMVECTOR P_prev = cap ? XMVectorLerp(P0, P1, t - resolution_rcp) : wi::math::CatmullRomCentripetal(P0, P1, P2, P3, t - resolution_rcp, curve_tension);
					XMVECTOR P_next = cap ? XMVectorLerp(P1, P2, t + resolution_rcp) : wi::math::CatmullRomCentripetal(P0, P1, P2, P3, t + resolution_rcp, curve_tension);
#else
					XMVECTOR P = XMVectorLerp(P1, P2, t);
					XMVECTOR P_prev = XMVectorLerp(P0, P1, t - resolution_rcp);
					XMVECTOR P_next = XMVectorLerp(P1, P2, t + resolution_rcp);
#endif

					XMVECTOR T = XMVector3Normalize(P_next - P_prev);
					XMVECTOR B = XMVector3Normalize(XMVector3Cross(T, XMVectorSet(0, 1, 0, 0)));
					B *= width;

					Vertex vert;
					vert.color = wi::math::Lerp(color0, color1, saturate(std::sin(segmenti + debugtimer) * 0.5f + 0.5f));

					XMStoreFloat4(&vert.position, XMVectorSetW(P - B + topalign, 1));
					std::memcpy(vertices + numVertices, &vert, sizeof(vert));
					numVertices++;

					XMStoreFloat4(&vert.position, XMVectorSetW(P + B + topalign, 1));
					std::memcpy(vertices + numVertices, &vert, sizeof(vert));
					numVertices++;

					segmenti += gradientsize;
				}
			}

			device->BindPipelineState(&pso_curve, cmd);

			const GPUBuffer* vbs[] = {
				&mem.buffer,
			};
			const uint32_t strides[] = {
				sizeof(Vertex),
			};
			const uint64_t offsets[] = {
				mem.offset,
			};
			device->BindVertexBuffers(vbs, 0, arraysize(vbs), strides, offsets, cmd);

			device->Draw(numVertices, 0, cmd);
		}

		device->EventEnd(cmd);
	}
}

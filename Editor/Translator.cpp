#include "stdafx.h"
#include "Translator.h"
#include "wiRenderer.h"
#include "wiInput.h"
#include "wiMath.h"
#include "shaders/ShaderInterop_Renderer.h"
#include "wiEventHandler.h"
#include "IconDefinitions.h"

using namespace wi::ecs;
using namespace wi::scene;
using namespace wi::graphics;
using namespace wi::primitive;

namespace Translator_Internal
{
	PipelineState pso_solidpart;
	PipelineState pso_wirepart;
	constexpr float origin_size = 0.2f;
	constexpr float axis_length = 3.5f;
	constexpr float plane_min = 0.5f;
	constexpr float plane_max = 1.5f;
	constexpr float circle_radius = axis_length;
	constexpr float circle_width = 1.0f;
	constexpr float circle2_radius = circle_radius + 0.7f;
	constexpr float circle2_width = 0.3f;
	constexpr float pick_tolerance = 0.3f;

	void LoadShaders()
	{
		GraphicsDevice* device = wi::graphics::GetDevice();

		{
			PipelineStateDesc desc;

			desc.vs = wi::renderer::GetShader(wi::enums::VSTYPE_VERTEXCOLOR);
			desc.ps = wi::renderer::GetShader(wi::enums::PSTYPE_VERTEXCOLOR);
			desc.il = wi::renderer::GetInputLayout(wi::enums::ILTYPE_VERTEXCOLOR);
			desc.dss = wi::renderer::GetDepthStencilState(wi::enums::DSSTYPE_DEFAULT);
			desc.rs = wi::renderer::GetRasterizerState(wi::enums::RSTYPE_DOUBLESIDED);
			desc.bs = wi::renderer::GetBlendState(wi::enums::BSTYPE_TRANSPARENT);
			desc.pt = PrimitiveTopology::TRIANGLELIST;

			device->CreatePipelineState(&desc, &pso_solidpart);
		}

		{
			PipelineStateDesc desc;

			desc.vs = wi::renderer::GetShader(wi::enums::VSTYPE_VERTEXCOLOR);
			desc.ps = wi::renderer::GetShader(wi::enums::PSTYPE_VERTEXCOLOR);
			desc.il = wi::renderer::GetInputLayout(wi::enums::ILTYPE_VERTEXCOLOR);
			desc.dss = wi::renderer::GetDepthStencilState(wi::enums::DSSTYPE_DEFAULT);
			desc.rs = wi::renderer::GetRasterizerState(wi::enums::RSTYPE_WIRE_DOUBLESIDED);
			desc.bs = wi::renderer::GetBlendState(wi::enums::BSTYPE_TRANSPARENT);
			desc.pt = PrimitiveTopology::LINELIST;

			device->CreatePipelineState(&desc, &pso_wirepart);
		}
	}


	struct Vertex
	{
		XMFLOAT4 position;
		XMFLOAT4 color;
	};
	const Vertex cubeVerts[] = {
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
}
using namespace Translator_Internal;

void Translator::Update(const CameraComponent& camera, const XMFLOAT4& currentMouse, const wi::Canvas& canvas)
{
	if (selected.empty())
	{
		transform.ClearTransform();
		transform.UpdateTransform();
		state = TRANSLATOR_IDLE;
		return;
	}

	dragStarted = false;
	dragEnded = false;

	XMVECTOR pos = transform.GetPositionV();

	// Non recursive selection will be computed to not apply recursive operations two times
	//	A recursive operation is for example translating a parent transform
	//	An other recursive operation is serializing selected parent entities
	Scene& scene = *this->scene;
	selectedEntitiesLookup.clear();
	for (auto& x : selected)
	{
		selectedEntitiesLookup.insert(x.entity);
	}
	selectedEntitiesNonRecursive.clear();
	for (Entity entity : selectedEntitiesLookup)
	{
		const HierarchyComponent* hier = scene.hierarchy.GetComponent(entity);
		if (hier == nullptr || selectedEntitiesLookup.count(hier->parentID) == 0)
		{
			selectedEntitiesNonRecursive.push_back(entity);
		}
	}

	if (IsEnabled())
	{
		PreTranslate();
		if (!has_selected_transform)
		{
			state = TRANSLATOR_IDLE;
			return;
		}

		const Ray ray = wi::renderer::GetPickRay((long)currentMouse.x, (long)currentMouse.y, canvas, camera);
		const XMVECTOR rayOrigin = XMLoadFloat3(&ray.origin);
		const XMVECTOR rayDir = XMLoadFloat3(&ray.direction);

		if (!dragging)
		{
			state = TRANSLATOR_IDLE;

			// Decide which state to enter for dragging:
			XMFLOAT3 p = transform.GetPosition();

			dist = is2D ? (camera.ortho_vertical_size * 0.025f) : std::max(wi::math::Distance(p, camera.Eye) * 0.05f, 0.0001f) * tool_scale;

			if (isScalator)
			{
				UpdateBox();
				box_handle = -1;
				float best_dist[] = { FLT_MAX, FLT_MAX, FLT_MAX, FLT_MAX }; // per BOX_ELEMENT
				int best_handle[] = { -1, -1, -1, -1 };
				for (int handle = 0; handle < box_handle_count; ++handle)
				{
					const BOX_ELEMENT element = GetBoxElement(handle);
					if (element == BOX_ELEMENT_NONE || !IsBoxHandleVisible(handle, camera))
						continue;
					float d = FLT_MAX;
					float tolerance = 0;
					if (element == BOX_ELEMENT_CORNER)
					{
						const XMVECTOR P = GetBoxHandlePosition(handle);
						tolerance = GetBoxHandleSize(P, camera) * 1.25f;
						const float t = XMVectorGetX(XMVector3Dot(P - rayOrigin, rayDir));
						if (t > 0 && XMVectorGetX(XMVector3Length(rayOrigin + rayDir * t - P)) < tolerance)
						{
							d = t;
						}
					}
					else if (element == BOX_ELEMENT_EDGE)
					{
						// closest points of ray and edge segment:
						XMVECTOR A, B;
						GetBoxEdge(handle, A, B);
						const XMVECTOR U = B - A;
						const XMVECTOR W = rayOrigin - A;
						const float b = XMVectorGetX(XMVector3Dot(rayDir, U));
						const float c = XMVectorGetX(XMVector3Dot(U, U));
						const float e = XMVectorGetX(XMVector3Dot(U, W));
						const float f = XMVectorGetX(XMVector3Dot(rayDir, W));
						const float denom = c - b * b;
						const float s = (std::abs(denom) > 0.000001f) ? wi::math::saturate((e - b * f) / denom) : 0;
						const XMVECTOR P = A + U * s;
						const float t = XMVectorGetX(XMVector3Dot(P - rayOrigin, rayDir));
						tolerance = GetBoxHandleSize(P, camera) * 0.5f;
						if (t > 0 && XMVectorGetX(XMVector3Length(rayOrigin + rayDir * t - P)) < tolerance)
						{
							d = t;
						}
					}
					else if (element == BOX_ELEMENT_FACE)
					{
						XMVECTOR corners[4];
						GetBoxFace(handle, corners);
						const XMVECTOR N = XMVector3Normalize(XMVector3Cross(corners[1] - corners[0], corners[3] - corners[0]));
						const float NdotD = XMVectorGetX(XMVector3Dot(N, rayDir));
						if (std::abs(NdotD) > 0.000001f)
						{
							const float t = XMVectorGetX(XMVector3Dot(N, corners[0] - rayOrigin)) / NdotD;
							const XMVECTOR P = rayOrigin + rayDir * t;
							const XMVECTOR U = corners[1] - corners[0];
							const XMVECTOR V = corners[3] - corners[0];
							const float u = XMVectorGetX(XMVector3Dot(P - corners[0], U)) / XMVectorGetX(XMVector3Dot(U, U));
							const float v = XMVectorGetX(XMVector3Dot(P - corners[0], V)) / XMVectorGetX(XMVector3Dot(V, V));
							if (t > 0 && u >= 0 && u <= 1 && v >= 0 && v <= 1)
							{
								d = t;
							}
						}
					}
					if (d < best_dist[element])
					{
						best_dist[element] = d;
						best_handle[element] = handle;
					}
				}
				if (best_handle[BOX_ELEMENT_CORNER] >= 0)
				{
					box_handle = best_handle[BOX_ELEMENT_CORNER];
				}
				else if (best_handle[BOX_ELEMENT_EDGE] >= 0)
				{
					box_handle = best_handle[BOX_ELEMENT_EDGE];
				}
				else
				{
					box_handle = best_handle[BOX_ELEMENT_FACE];
				}
				if (box_handle >= 0)
				{
					state = TRANSLATOR_XYZ;
				}
			}
			else if (isRotator)
			{
				XMMATRIX localRotation = GetLocalRotation();
				XMVECTOR localX = XMVector3TransformNormal(XMVectorSet(1, 0, 0, 0), localRotation);
				XMVECTOR localY = XMVector3TransformNormal(XMVectorSet(0, 1, 0, 0), localRotation);
				XMVECTOR localZ = XMVector3TransformNormal(XMVectorSet(0, 0, 1, 0), localRotation);

				XMVECTOR plane_zy = XMPlaneFromPointNormal(pos, localX);
				XMVECTOR plane_xz = XMPlaneFromPointNormal(pos, localY);
				XMVECTOR plane_xy = XMPlaneFromPointNormal(pos, localZ);

				XMVECTOR intersection = XMPlaneIntersectLine(plane_zy, rayOrigin, rayOrigin + rayDir * camera.zFarP);
				float dist_x = XMVectorGetX(XMVector3LengthSq(intersection - rayOrigin));
				float len_x = XMVectorGetX(XMVector3Length(intersection - pos)) / dist;
				intersection = XMPlaneIntersectLine(plane_xz, rayOrigin, rayOrigin + rayDir * camera.zFarP);
				float dist_y = XMVectorGetX(XMVector3LengthSq(intersection - rayOrigin));
				float len_y = XMVectorGetX(XMVector3Length(intersection - pos)) / dist;
				intersection = XMPlaneIntersectLine(plane_xy, rayOrigin, rayOrigin + rayDir * camera.zFarP);
				float dist_z = XMVectorGetX(XMVector3LengthSq(intersection - rayOrigin));
				float len_z = XMVectorGetX(XMVector3Length(intersection - pos)) / dist;

				const float thick = tool_thickness;
				float range = std::max(circle_width * thick * 0.5f, pick_tolerance);
				float perimeter = circle_radius - circle_width * thick * 0.5f;
				float best_dist = std::numeric_limits<float>::max();

				if (!is2D)
				{
					if (std::abs(perimeter - len_x) <= range && dist_x < best_dist)
					{
						state = TRANSLATOR_X;
						XMStoreFloat3(&axis, localX);
						best_dist = dist_x;
					}
					if (std::abs(perimeter - len_y) <= range && dist_y < best_dist)
					{
						state = TRANSLATOR_Y;
						XMStoreFloat3(&axis, localY);
						best_dist = dist_y;
					}
				}
				if (std::abs(perimeter - len_z) <= range && dist_z < best_dist)
				{
					state = TRANSLATOR_Z;
					XMStoreFloat3(&axis, localZ);
					best_dist = dist_z;
				}

				XMVECTOR screen_normal = XMVector3Normalize(camera.GetEye() - pos);
				XMVECTOR plane_screen = XMPlaneFromPointNormal(pos, screen_normal);
				intersection = XMPlaneIntersectLine(plane_screen, rayOrigin, rayOrigin + rayDir * camera.zFarP);
				float len_screen = XMVectorGetX(XMVector3Length(intersection - pos)) / dist;
				range = std::max(circle2_width * thick * 0.5f, pick_tolerance);
				perimeter = circle2_radius - circle2_width * thick * 0.5f;
				if (std::abs(perimeter - len_screen) <= range)
				{
					state = TRANSLATOR_XYZ;
					XMStoreFloat3(&axis, screen_normal);
				}

			}
			else
			{
				XMMATRIX localRotation = GetLocalRotation();
				AABB aabb_origin;
				aabb_origin.createFromHalfWidth(p, XMFLOAT3(origin_size * dist, origin_size * dist, origin_size * dist));

				XMFLOAT3 maxp;
				XMStoreFloat3(&maxp, pos + XMVector3Transform(XMVectorSet(axis_length, 0, 0, 0) * dist, localRotation * GetMirrorMatrix(TRANSLATOR_X, camera)));
				AABB aabb_x = AABB::Merge(AABB(wi::math::Min(p, maxp), wi::math::Max(p, maxp)), aabb_origin);

				XMStoreFloat3(&maxp, pos + XMVector3Transform(XMVectorSet(0, axis_length, 0, 0) * dist, localRotation * GetMirrorMatrix(TRANSLATOR_Y, camera)));
				AABB aabb_y = AABB::Merge(AABB(wi::math::Min(p, maxp), wi::math::Max(p, maxp)), aabb_origin);

				XMStoreFloat3(&maxp, pos + XMVector3Transform(XMVectorSet(0, 0, axis_length, 0) * dist, localRotation * GetMirrorMatrix(TRANSLATOR_Z, camera)));
				AABB aabb_z = AABB::Merge(AABB(wi::math::Min(p, maxp), wi::math::Max(p, maxp)), aabb_origin);

				XMFLOAT3 minp;
				XMStoreFloat3(&minp, pos + XMVector3Transform(XMVectorSet(plane_min, plane_min, 0, 0) * dist, localRotation * GetMirrorMatrix(TRANSLATOR_XY, camera)));
				XMStoreFloat3(&maxp, pos + XMVector3Transform(XMVectorSet(plane_max, plane_max, 0, 0) * dist, localRotation * GetMirrorMatrix(TRANSLATOR_XY, camera)));
				AABB aabb_xy = AABB(wi::math::Min(minp, maxp), wi::math::Max(minp, maxp));

				XMStoreFloat3(&minp, pos + XMVector3Transform(XMVectorSet(plane_min, 0, plane_min, 0) * dist, localRotation * GetMirrorMatrix(TRANSLATOR_XZ, camera)));
				XMStoreFloat3(&maxp, pos + XMVector3Transform(XMVectorSet(plane_max, 0, plane_max, 0) * dist, localRotation * GetMirrorMatrix(TRANSLATOR_XZ, camera)));
				AABB aabb_xz = AABB(wi::math::Min(minp, maxp), wi::math::Max(minp, maxp));

				XMStoreFloat3(&minp, pos + XMVector3Transform(XMVectorSet(0, plane_min, plane_min, 0) * dist, localRotation * GetMirrorMatrix(TRANSLATOR_YZ, camera)));
				XMStoreFloat3(&maxp, pos + XMVector3Transform(XMVectorSet(0, plane_max, plane_max, 0) * dist, localRotation * GetMirrorMatrix(TRANSLATOR_YZ, camera)));
				AABB aabb_yz = AABB(wi::math::Min(minp, maxp), wi::math::Max(minp, maxp));

				if (aabb_origin.intersects(ray))
				{
					state = TRANSLATOR_XYZ;
				}
				else if (aabb_x.intersects(ray))
				{
					state = TRANSLATOR_X;
				}
				else if (aabb_y.intersects(ray))
				{
					state = TRANSLATOR_Y;
				}
				else if (!is2D && aabb_z.intersects(ray))
				{
					state = TRANSLATOR_Z;
				}

				if (isTranslator && state != TRANSLATOR_XYZ)
				{
					// these can overlap, so take closest one (by checking plane ray trace distance):
					XMVECTOR N = XMVector3TransformNormal(XMVectorSet(0, 0, 1, 0), localRotation);

					float prio = FLT_MAX;
					if (aabb_xy.intersects(ray))
					{
						state = TRANSLATOR_XY;
						prio = XMVectorGetX(XMVector3Dot(N, (rayOrigin - pos) / XMVectorAbs(XMVector3Dot(N, rayDir))));
					}

					N = XMVector3TransformNormal(XMVectorSet(0, 1, 0, 0), localRotation);
					float d = XMVectorGetX(XMVector3Dot(N, (rayOrigin - pos) / XMVectorAbs(XMVector3Dot(N, rayDir))));
					if (d < prio && aabb_xz.intersects(ray))
					{
						state = TRANSLATOR_XZ;
						prio = d;
					}

					N = XMVector3TransformNormal(XMVectorSet(1, 0, 0, 0), localRotation);
					d = XMVectorGetX(XMVector3Dot(N, (rayOrigin - pos) / XMVectorAbs(XMVector3Dot(N, rayDir))));
					if (d < prio && aabb_yz.intersects(ray))
					{
						state = TRANSLATOR_YZ;
					}
				}
			}
		}

		if (dragging || (state != TRANSLATOR_IDLE && (wi::input::Press(wi::input::MOUSE_BUTTON_LEFT) || wi::input::IsTouchPanning())))
		{
			// Dragging operation:
			if (isScalator)
			{
				if (box_handle < 0)
				{
					state = TRANSLATOR_IDLE;
					return;
				}
				const XMINT3 dir = GetBoxHandleDirection(box_handle);
				const float dirs[] = { (float)dir.x, (float)dir.y, (float)dir.z };
				const XMMATRIX R = XMLoadFloat3x3(&box_rotation);
				const XMMATRIX R_inverse = XMMatrixTranspose(R);

				if (!dragging)
				{
					box_min_start = box_min;
					box_max_start = box_max;

					// The opposite side of the dragged handle stays in place:
					const float mins[] = { box_min.x, box_min.y, box_min.z };
					const float maxs[] = { box_max.x, box_max.y, box_max.z };
					float anchor[3];
					for (int i = 0; i < 3; ++i)
					{
						if (dirs[i] > 0 && !box_flat[i])
						{
							anchor[i] = mins[i];
						}
						else if (dirs[i] < 0 && !box_flat[i])
						{
							anchor[i] = maxs[i];
						}
						else
						{
							anchor[i] = (mins[i] + maxs[i]) * 0.5f;
						}
					}
					box_anchor = XMFLOAT3(anchor[0], anchor[1], anchor[2]);

					// Drag plane is facing the camera, but constrained to the axes that the handle can scale:
					const int axis_count = std::abs(dir.x) + std::abs(dir.y) + std::abs(dir.z);
					XMVECTOR planeNormal;
					if (axis_count == 1)
					{
						const XMVECTOR axis = XMVector3TransformNormal(XMVectorSet(dirs[0], dirs[1], dirs[2], 0), R);
						const XMVECTOR wrong = XMVector3Cross(rayDir, axis);
						planeNormal = XMVector3Cross(wrong, axis);
					}
					else if (axis_count == 2)
					{
						planeNormal = XMVector3TransformNormal(XMVectorSet(dir.x == 0 ? 1.0f : 0.0f, dir.y == 0 ? 1.0f : 0.0f, dir.z == 0 ? 1.0f : 0.0f, 0), R);
					}
					else
					{
						planeNormal = camera.GetAt();
					}
					XMStoreFloat4(&drag_plane, XMPlaneFromPointNormal(GetBoxHandlePosition(box_handle), XMVector3Normalize(planeNormal)));
				}

				const XMVECTOR plane = XMLoadFloat4(&drag_plane);
				if (!(XMVectorGetX(XMVectorAbs(XMVector3Dot(XMPlaneNormalize(plane), rayDir))) >= 0.001f)) // negated so that NaN from a degenerate plane is also rejected
				{
					if (!dragging)
					{
						state = TRANSLATOR_IDLE;
					}
					return;
				}
				const XMVECTOR intersection = XMPlaneIntersectLine(plane, rayOrigin, rayOrigin + rayDir * camera.zFarP);

				if (!dragging)
				{
					dragStarted = true;
					transform_start = transform;
					XMStoreFloat3(&intersection_start, intersection);
					matrices_start = matrices_current;
				}

				// Delta movement of the handle in box space:
				XMFLOAT3 delta;
				XMStoreFloat3(&delta, XMVector3TransformNormal(intersection - XMLoadFloat3(&intersection_start), R_inverse));
				const float deltas[] = { delta.x, delta.y, delta.z };

				// Handle offset from the anchor in box space at drag start:
				const float anchors[] = { box_anchor.x, box_anchor.y, box_anchor.z };
				const float mins[] = { box_min_start.x, box_min_start.y, box_min_start.z };
				const float maxs[] = { box_max_start.x, box_max_start.y, box_max_start.z };
				float offsets[3];
				for (int i = 0; i < 3; ++i)
				{
					offsets[i] = (mins[i] + maxs[i]) * 0.5f + dirs[i] * (maxs[i] - mins[i]) * 0.5f - anchors[i];
				}

				float scale[] = { 1, 1, 1 };
				if (wi::input::Down(wi::input::BUTTON::KEYBOARD_BUTTON_LSHIFT) || wi::input::Down(wi::input::BUTTON::KEYBOARD_BUTTON_RSHIFT))
				{
					// Uniform scaling: movement is projected onto the direction from anchor to handle
					const float offset_sq = offsets[0] * offsets[0] + offsets[1] * offsets[1] + offsets[2] * offsets[2];
					const float uniform = offset_sq > 0 ? (1 + (deltas[0] * offsets[0] + deltas[1] * offsets[1] + deltas[2] * offsets[2]) / offset_sq) : 1;
					scale[0] = scale[1] = scale[2] = uniform;
				}
				else
				{
					for (int i = 0; i < 3; ++i)
					{
						if (dirs[i] != 0 && std::abs(offsets[i]) > 0)
						{
							scale[i] = (offsets[i] + deltas[i]) / offsets[i];
						}
					}
				}
				const bool uniform = scale[0] == scale[1] && scale[1] == scale[2];
				for (int i = 0; i < 3; ++i)
				{
					if (wi::input::Down(wi::input::BUTTON::KEYBOARD_BUTTON_LCONTROL) || wi::input::Down(wi::input::BUTTON::KEYBOARD_BUTTON_RCONTROL))
					{
						// Snap mode:
						if (dirs[i] != 0 || uniform)
						{
							scale[i] = std::max(scale_snap, std::round(scale[i] / scale_snap) * scale_snap);
						}
					}
					scale[i] = std::max(0.001f, scale[i]); // no flipping or zero scale
				}
				box_scale = XMFLOAT3(scale[0], scale[1], scale[2]);

				// Current box:
				box_min = XMFLOAT3(anchors[0] + (mins[0] - anchors[0]) * scale[0], anchors[1] + (mins[1] - anchors[1]) * scale[1], anchors[2] + (mins[2] - anchors[2]) * scale[2]);
				box_max = XMFLOAT3(anchors[0] + (maxs[0] - anchors[0]) * scale[0], anchors[1] + (maxs[1] - anchors[1]) * scale[1], anchors[2] + (maxs[2] - anchors[2]) * scale[2]);

				// Scaling around the anchor in box space, applied to the selection relative to the translator transform:
				//	The translator transform is kept unchanged, because scaling in rotated box space can't be expressed with it
				const XMVECTOR A = XMLoadFloat3(&box_anchor);
				const XMMATRIX M = R_inverse * XMMatrixTranslationFromVector(-A) * XMMatrixScaling(scale[0], scale[1], scale[2]) * XMMatrixTranslationFromVector(A) * R;
				transform = transform_start;
				const XMMATRIX T = XMLoadFloat4x4(&transform_start.world);
				const XMMATRIX relative = T * M * XMMatrixInverse(nullptr, T);
				matrices_current.resize(matrices_start.size());
				for (size_t i = 0; i < matrices_start.size(); ++i)
				{
					XMStoreFloat4x4(&matrices_current[i], XMLoadFloat4x4(&matrices_start[i]) * relative);
				}
			}
			else if (isRotator)
			{
				XMVECTOR intersection = XMPlaneIntersectLine(XMPlaneFromPointNormal(pos, XMLoadFloat3(&axis)), rayOrigin, rayOrigin + rayDir * camera.zFarP);

				if (!dragging)
				{
					dragStarted = true;
					transform_start = transform;
					XMStoreFloat3(&intersection_start, intersection);
					matrices_start = matrices_current;
				}
				XMVECTOR intersectionPrev = XMLoadFloat3(&intersection_start);

				XMVECTOR o = XMVector3Normalize(intersectionPrev - pos);
				XMVECTOR c = XMVector3Normalize(intersection - pos);
				XMFLOAT3 original, current;
				XMStoreFloat3(&original, o);
				XMStoreFloat3(&current, c);
				angle = wi::math::GetAngle(original, current, axis);

				switch (state)
				{
				case Translator::TRANSLATOR_X:
					angle_start = wi::math::GetAngle(XMFLOAT3(0, 1, 0), original, axis);
					break;
				case Translator::TRANSLATOR_Y:
					angle_start = wi::math::GetAngle(XMFLOAT3(0, 0, 1), original, axis);
					break;
				case Translator::TRANSLATOR_Z:
					angle_start = wi::math::GetAngle(XMFLOAT3(1, 0, 0), original, axis);
					break;
				case Translator::TRANSLATOR_XYZ:
					{
						XMMATRIX M = XMMatrixInverse(nullptr, XMMatrixLookToLH(XMVectorZero(), XMVector3Normalize(transform.GetPositionV() - camera.GetEye()), camera.GetUp()));
						XMFLOAT3 ref;
						XMStoreFloat3(&ref, XMVector3TransformNormal(XMVectorSet(0, 1, 0, 0), M));
						angle_start = wi::math::GetAngle(ref, original, axis);
					}
					break;
				default:
					break;
				}

				if (wi::input::Down(wi::input::BUTTON::KEYBOARD_BUTTON_LCONTROL))
				{
					// Snap mode:
					angle = std::round(angle / rotate_snap) * rotate_snap;
				}
				angle = std::fmod(angle, XM_2PI);

				transform = transform_start;
				transform.Rotate(XMQuaternionRotationAxis(XMLoadFloat3(&axis), angle));
			}
			else
			{
				XMVECTOR plane, planeNormal;
				XMMATRIX localRotation = GetLocalRotation();
				if (state == TRANSLATOR_X)
				{
					XMVECTOR axis = XMVector3TransformNormal(XMVectorSet(1, 0, 0, 0), localRotation);
					XMVECTOR wrong = XMVector3Cross(rayDir, axis);
					planeNormal = XMVector3Cross(wrong, axis);
					XMStoreFloat3(&this->axis, axis);
				}
				else if (state == TRANSLATOR_Y)
				{
					XMVECTOR axis = XMVector3TransformNormal(XMVectorSet(0, 1, 0, 0), localRotation);
					XMVECTOR wrong = XMVector3Cross(rayDir, axis);
					planeNormal = XMVector3Cross(wrong, axis);
					XMStoreFloat3(&this->axis, axis);
				}
				else if (state == TRANSLATOR_Z)
				{
					XMVECTOR axis = XMVector3TransformNormal(XMVectorSet(0, 0, 1, 0), localRotation);
					XMVECTOR wrong = XMVector3Cross(rayDir, axis);
					planeNormal = XMVector3Cross(wrong, axis);
					XMStoreFloat3(&this->axis, axis);
				}
				else if (state == TRANSLATOR_XY)
				{
					planeNormal = XMVector3TransformNormal(XMVectorSet(0, 0, 1, 0), localRotation);
				}
				else if (state == TRANSLATOR_XZ)
				{
					planeNormal = XMVector3TransformNormal(XMVectorSet(0, 1, 0, 0), localRotation);
				}
				else if (state == TRANSLATOR_YZ)
				{
					planeNormal = XMVector3TransformNormal(XMVectorSet(1, 0, 0, 0), localRotation);
				}
				else
				{
					// xyz
					planeNormal = camera.GetAt();
				}

				// Use stored plane from drag start to avoid drift
				if (dragging)
				{
					plane = XMLoadFloat4(&drag_plane);
				}
				else
				{
					planeNormal = XMVector3Normalize(planeNormal);
					if (XMVectorGetX(XMVector3Dot(planeNormal, rayDir)) > 0)
					{
						planeNormal = -planeNormal; // always face the camera
					}
					plane = XMPlaneFromPointNormal(pos, planeNormal);
				}

				// The ray doesn't hit the front of the plane if it's parallel to it or the cursor is beyond the plane's horizon
				const bool beyond_horizon = XMVectorGetX(XMVector3Dot(plane, rayDir)) > -0.001f;
				if (beyond_horizon && !dragging)
				{
					state = TRANSLATOR_IDLE;
					return;
				}
				XMVECTOR intersection = XMPlaneIntersectLine(plane, rayOrigin, rayOrigin + rayDir * camera.zFarP);

				if (!dragging)
				{
					dragStarted = true;
					transform_start = transform;
					XMStoreFloat3(&intersection_start, intersection);
					XMStoreFloat4(&drag_plane, plane);
					matrices_start = matrices_current;
				}
				XMVECTOR intersectionPrev = XMLoadFloat3(&intersection_start);

				XMVECTOR startPosition = transform_start.GetPositionV();
				XMVECTOR deltaV;
				if (state == TRANSLATOR_X)
				{
					XMVECTOR axisDir = XMVector3TransformNormal(XMVectorSet(1, 0, 0, 0), localRotation);
					XMVECTOR A = startPosition, B = startPosition + axisDir;
					XMVECTOR P = wi::math::ClosestPointOnLine(A, B, intersection);
					XMVECTOR PPrev = wi::math::ClosestPointOnLine(A, B, intersectionPrev);
					deltaV = P - PPrev;
				}
				else if (state == TRANSLATOR_Y)
				{
					XMVECTOR axisDir = XMVector3TransformNormal(XMVectorSet(0, 1, 0, 0), localRotation);
					XMVECTOR A = startPosition, B = startPosition + axisDir;
					XMVECTOR P = wi::math::ClosestPointOnLine(A, B, intersection);
					XMVECTOR PPrev = wi::math::ClosestPointOnLine(A, B, intersectionPrev);
					deltaV = P - PPrev;
				}
				else if (state == TRANSLATOR_Z)
				{
					XMVECTOR axisDir = XMVector3TransformNormal(XMVectorSet(0, 0, 1, 0), localRotation);
					XMVECTOR A = startPosition, B = startPosition + axisDir;
					XMVECTOR P = wi::math::ClosestPointOnLine(A, B, intersection);
					XMVECTOR PPrev = wi::math::ClosestPointOnLine(A, B, intersectionPrev);
					deltaV = P - PPrev;
				}
				else
				{
					deltaV = intersection - intersectionPrev;
				}

				// In perspective, the object goes to infinity as the cursor approaches the horizon, and beyond that the intersection
				//	flips to behind the camera. Limit the distance, and stay at that limit while the cursor is beyond the horizon
				const float max_distance = dist * 400; // 20x the camera distance at drag start
				if (beyond_horizon)
				{
					const bool single_axis = state == TRANSLATOR_X || state == TRANSLATOR_Y || state == TRANSLATOR_Z;
					const XMVECTOR axisDir = XMLoadFloat3(&axis);
					const XMVECTOR direction = single_axis ? axisDir * XMVector3Dot(axisDir, rayDir) : rayDir - plane * XMVector3Dot(plane, rayDir);
					deltaV = XMVector3Normalize(XMVectorSetW(direction, 0)) * max_distance;
				}
				else
				{
					deltaV = XMVector3ClampLength(deltaV, 0, max_distance);
				}

				transform = transform_start;
				if (isTranslator)
				{
					transform.Translate(deltaV);
				}

				if (wi::input::Down(wi::input::BUTTON::KEYBOARD_BUTTON_LCONTROL) || wi::input::Down(wi::input::BUTTON::KEYBOARD_BUTTON_RCONTROL))
				{
					// Snap to grid mode:
					if (isTranslator)
					{
						transform.translation_local.x = std::round(transform.translation_local.x / translate_snap) * translate_snap;
						transform.translation_local.y = std::round(transform.translation_local.y / translate_snap) * translate_snap;
						transform.translation_local.z = std::round(transform.translation_local.z / translate_snap) * translate_snap;
					}
				}
				if (isTranslator && (wi::input::Down(wi::input::BUTTON::KEYBOARD_BUTTON_LSHIFT) || wi::input::Down(wi::input::BUTTON::KEYBOARD_BUTTON_RSHIFT)))
				{
					// Snap to surface mode:

					// 1.) Collect all objects which could be in the hierarchy of any of the selected ones
					//	This is important because we could select a top parent that doesn't have object
					//	but I still want to disable children's filters
					selectedWithHierarchy.clear();
					for (size_t i = 0; i < scene.objects.GetCount(); ++i)
					{
						Entity entity = scene.objects.GetEntity(i);
						for (auto& potential_parent : selectedEntitiesNonRecursive)
						{
							if (entity == potential_parent || scene.Entity_IsDescendant(entity, potential_parent))
							{
								selectedWithHierarchy.push_back(entity);
								break;
							}
						}
					}

					// 2.) Disable all object filters which are part of selection hierarchy for the next picking
					//	This is to filter them out from picking, we only want to pick what's underneath
					temp_filters.reserve(selectedWithHierarchy.size());
					for (auto& entity : selectedWithHierarchy)
					{
						ObjectComponent* object = scene.objects.GetComponent(entity);
						if (object == nullptr)
							continue;
						temp_filters.push_back(uint64_t(object->filterMask) | (uint64_t(object->filterMaskDynamic) << 32ull));
						object->filterMask = 0;
						object->filterMaskDynamic = 0;
					}

					// 3.) Pick into scene to determine placement position
					Ray ray = wi::renderer::GetPickRay((long)currentMouse.x, (long)currentMouse.y, canvas, camera);
					wi::scene::Scene::RayIntersectionResult result = scene.Intersects(ray, wi::enums::FILTER_OBJECT_ALL);
					transform.translation_local = result.position;

					// 4.) Restore all filters to original values
					size_t ind = 0;
					for (auto& entity : selectedWithHierarchy)
					{
						ObjectComponent* object = scene.objects.GetComponent(entity);
						if (object == nullptr)
							continue;
						uint64_t tmp = temp_filters[ind++];
						object->filterMask = uint32_t(tmp);
						object->filterMaskDynamic = uint32_t(tmp >> 32ull);
					}
				}
			}

			transform.UpdateTransform();

			dragging = true;
		}

		if (isScalator || isRotator || isTranslator)
		{
			if (dragging)
			{
				PostTranslate();
			}
		}

		if (!wi::input::Down(wi::input::MOUSE_BUTTON_LEFT) && !wi::input::IsTouchPanning())
		{
			if (dragging)
			{
				dragEnded = true;
			}
			dragging = false;
		}
	}
	else
	{
		if (dragging)
		{
			dragEnded = true;
		}
		dragging = false;
		state = TRANSLATOR_IDLE;
	}
}
void Translator::Draw(const CameraComponent& camera, const XMFLOAT4& currentMouse, CommandList cmd) const
{
	if (!IsEnabled() || selected.empty() || !has_selected_transform)
	{
		return;
	}

	static bool shaders_loaded = false;
	if (!shaders_loaded)
	{
		shaders_loaded = true;
		static wi::eventhandler::Handle handle = wi::eventhandler::Subscribe(wi::eventhandler::EVENT_RELOAD_SHADERS, [](uint64_t userdata) { Translator_Internal::LoadShaders(); });
		Translator_Internal::LoadShaders();
	}

	GraphicsDevice* device = wi::graphics::GetDevice();

	device->EventBegin("Translator", cmd);

	CameraComponent cam_tmp = camera;
	cam_tmp.jitter = XMFLOAT2(0, 0); // remove temporal jitter
	cam_tmp.UpdateCamera();
	XMMATRIX VP = cam_tmp.GetViewProjection();

	MiscCB sb;

	XMMATRIX localRotation = GetLocalRotation();
	XMMATRIX mat = XMMatrixScaling(dist, dist, dist) * localRotation * XMMatrixTranslationFromVector(transform.GetPositionV()) * VP;
	XMMATRIX matX = XMMatrixIdentity();
	XMMATRIX matY = XMMatrixRotationZ(XM_PIDIV2)*XMMatrixRotationY(XM_PIDIV2);
	XMMATRIX matZ = XMMatrixRotationY(-XM_PIDIV2)*XMMatrixRotationZ(-XM_PIDIV2);

	constexpr float channel_min = 0.25f; // min color channel, to avoid pure red/green/blue
	constexpr XMFLOAT4 highlight_color = XMFLOAT4(1, 0.6f, 0, 1);

	// Axes:
	if (!isScalator)
	{
		device->BindPipelineState(&pso_solidpart, cmd);

		uint32_t vertexCount = 0;
		GraphicsDevice::GPUAllocation mem;

		if (isRotator)
		{
			constexpr uint32_t segmentCount = 90;
			constexpr uint32_t circle_triangleCount = segmentCount * 2;
			vertexCount = circle_triangleCount * 3;
			mem = device->AllocateGPU(sizeof(Vertex) * vertexCount, cmd);
			uint8_t* dst = (uint8_t*)mem.data;
			for (uint32_t i = 0; i < segmentCount; ++i)
			{
				const float angle0 = (float)i / (float)segmentCount * XM_2PI;
				const float angle1 = (float)(i + 1) / (float)segmentCount * XM_2PI;

				// circle:
				const float cw = circle_width * tool_thickness;
				const float circle_radius_inner = circle_radius - cw;
				const Vertex verts[] = {
					{XMFLOAT4(0, std::sin(angle0) * circle_radius_inner, std::cos(angle0) * circle_radius_inner, 1), XMFLOAT4(1,1,1,1)},
					{XMFLOAT4(0, std::sin(angle1) * circle_radius_inner, std::cos(angle1) * circle_radius_inner, 1), XMFLOAT4(1,1,1,1)},
					{XMFLOAT4(0, std::sin(angle0) * circle_radius, std::cos(angle0) * circle_radius, 1), XMFLOAT4(1,1,1,1)},
					{XMFLOAT4(0, std::sin(angle0) * circle_radius, std::cos(angle0) * circle_radius, 1), XMFLOAT4(1,1,1,1)},
					{XMFLOAT4(0, std::sin(angle1) * circle_radius, std::cos(angle1) * circle_radius, 1), XMFLOAT4(1,1,1,1)},
					{XMFLOAT4(0, std::sin(angle1) * circle_radius_inner, std::cos(angle1) * circle_radius_inner, 1), XMFLOAT4(1,1,1,1)},
				};
				std::memcpy(dst, verts, sizeof(verts));
				dst += sizeof(verts);
			}
		}
		else
		{
			constexpr uint32_t segmentCount = 18;
			constexpr uint32_t cylinder_triangleCount = segmentCount * 2;
			constexpr uint32_t cone_triangleCount = cylinder_triangleCount;
			vertexCount = (cylinder_triangleCount + cone_triangleCount) * 3;
			mem = device->AllocateGPU(sizeof(Vertex) * vertexCount, cmd);

			constexpr float cone_length = 0.75f;
			const float cylinder_length = axis_length - cone_length;
			uint8_t* dst = (uint8_t*)mem.data;
			for (uint32_t i = 0; i < segmentCount; ++i)
			{
				const float angle0 = (float)i / (float)segmentCount * XM_2PI;
				const float angle1 = (float)(i + 1) / (float)segmentCount * XM_2PI;
				// cylinder base:
				{
					const float cylinder_radius = 0.075f * tool_thickness;
					const Vertex verts[] = {
						{XMFLOAT4(origin_size, std::sin(angle0) * cylinder_radius, std::cos(angle0) * cylinder_radius, 1), XMFLOAT4(1,1,1,1)},
						{XMFLOAT4(origin_size, std::sin(angle1) * cylinder_radius, std::cos(angle1) * cylinder_radius, 1), XMFLOAT4(1,1,1,1)},
						{XMFLOAT4(cylinder_length, std::sin(angle0) * cylinder_radius, std::cos(angle0) * cylinder_radius, 1), XMFLOAT4(1,1,1,1)},
						{XMFLOAT4(cylinder_length, std::sin(angle0) * cylinder_radius, std::cos(angle0) * cylinder_radius, 1), XMFLOAT4(1,1,1,1)},
						{XMFLOAT4(cylinder_length, std::sin(angle1) * cylinder_radius, std::cos(angle1) * cylinder_radius, 1), XMFLOAT4(1,1,1,1)},
						{XMFLOAT4(origin_size, std::sin(angle1) * cylinder_radius, std::cos(angle1) * cylinder_radius, 1), XMFLOAT4(1,1,1,1)},
					};
					std::memcpy(dst, verts, sizeof(verts));
					dst += sizeof(verts);
				}
				{
					// cone cap:
					const float cone_radius = origin_size * tool_thickness;
					const Vertex verts[] = {
						{XMFLOAT4(cylinder_length, 0, 0, 1), XMFLOAT4(1,1,1,1)},
						{XMFLOAT4(cylinder_length, std::sin(angle0) * cone_radius, std::cos(angle0) * cone_radius, 1), XMFLOAT4(1,1,1,1)},
						{XMFLOAT4(cylinder_length, std::sin(angle1) * cone_radius, std::cos(angle1) * cone_radius, 1), XMFLOAT4(1,1,1,1)},
						{XMFLOAT4(axis_length, 0, 0, 1), XMFLOAT4(1,1,1,1)},
						{XMFLOAT4(cylinder_length, std::sin(angle0) * cone_radius, std::cos(angle0) * cone_radius, 1), XMFLOAT4(1,1,1,1)},
						{XMFLOAT4(cylinder_length, std::sin(angle1) * cone_radius, std::cos(angle1) * cone_radius, 1), XMFLOAT4(1,1,1,1)},
					};
					std::memcpy(dst, verts, sizeof(verts));
					dst += sizeof(verts);
				}
			}

		}

		const GPUBuffer* vbs[] = {
			&mem.buffer,
		};
		constexpr uint32_t strides[] = {
			sizeof(Vertex),
		};
		const uint64_t offsets[] = {
			mem.offset,
		};
		device->BindVertexBuffers(vbs, 0, arraysize(vbs), strides, offsets, cmd);

		float darken = 1;

		if (!isRotator || !is2D)
		{
			// x
			XMStoreFloat4x4(&sb.g_xTransform, matX * GetMirrorMatrix(TRANSLATOR_X, camera) * mat);
			darken = isLocalSpace ? 1 : (camera.Eye.x < transform.translation_local.x ? tool_darken_negative_axes : 1);
			sb.g_xColor = state == TRANSLATOR_X ? highlight_color : XMFLOAT4(darken, channel_min * darken, channel_min * darken, 1);
			sb.g_xColor.w *= tool_opacity;
			device->BindDynamicConstantBuffer(sb, CBSLOT_RENDERER_MISC, cmd);
			device->Draw(vertexCount, 0, cmd);

			// y
			XMStoreFloat4x4(&sb.g_xTransform, matY * GetMirrorMatrix(TRANSLATOR_Y, camera) * mat);
			darken = isLocalSpace ? 1 : (camera.Eye.y < transform.translation_local.y ? tool_darken_negative_axes : 1);
			sb.g_xColor = state == TRANSLATOR_Y ? highlight_color : XMFLOAT4(channel_min * darken, darken, channel_min * darken, 1);
			sb.g_xColor.w *= tool_opacity;
			device->BindDynamicConstantBuffer(sb, CBSLOT_RENDERER_MISC, cmd);
			device->Draw(vertexCount, 0, cmd);
		}

		if (!is2D || isRotator)
		{
			// z
			XMStoreFloat4x4(&sb.g_xTransform, matZ * GetMirrorMatrix(TRANSLATOR_Z, camera) * mat);
			darken = isLocalSpace ? 1 : (camera.Eye.z < transform.translation_local.z ? tool_darken_negative_axes : 1);
			sb.g_xColor = state == TRANSLATOR_Z ? highlight_color : XMFLOAT4(channel_min * darken, channel_min * darken, darken, 1);
			sb.g_xColor.w *= tool_opacity;
			device->BindDynamicConstantBuffer(sb, CBSLOT_RENDERER_MISC, cmd);
			device->Draw(vertexCount, 0, cmd);
		}

	}

	if (isRotator && !is2D)
	{
		// Another circle for rotator, a bit thinner and screen facing, so new geo:
		constexpr uint32_t segmentCount = 90;
		constexpr uint32_t circle2_triangleCount = segmentCount * 2;
		uint32_t vertexCount = circle2_triangleCount * 3;
		GraphicsDevice::GPUAllocation mem = device->AllocateGPU(sizeof(Vertex) * vertexCount, cmd);
		uint8_t* dst = (uint8_t*)mem.data;
		for (uint32_t i = 0; i < segmentCount; ++i)
		{
			const float angle0 = (float)i / (float)segmentCount * XM_2PI;
			const float angle1 = (float)(i + 1) / (float)segmentCount * XM_2PI;

			// circle:
			const float c2w = circle2_width * tool_thickness;
			const float circle2_radius_inner = circle2_radius - c2w;
			const Vertex verts[] = {
				{XMFLOAT4(0, std::sin(angle0) * circle2_radius_inner, std::cos(angle0) * circle2_radius_inner, 1), XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(0, std::sin(angle1) * circle2_radius_inner, std::cos(angle1) * circle2_radius_inner, 1), XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(0, std::sin(angle0) * circle2_radius, std::cos(angle0) * circle2_radius, 1), XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(0, std::sin(angle0) * circle2_radius, std::cos(angle0) * circle2_radius, 1), XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(0, std::sin(angle1) * circle2_radius, std::cos(angle1) * circle2_radius, 1), XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(0, std::sin(angle1) * circle2_radius_inner, std::cos(angle1) * circle2_radius_inner, 1), XMFLOAT4(1,1,1,1)},
			};
			std::memcpy(dst, verts, sizeof(verts));
			dst += sizeof(verts);
		}

		const GPUBuffer* vbs[] = {
			&mem.buffer,
		};
		constexpr uint32_t strides[] = {
			sizeof(Vertex),
		};
		const uint64_t offsets[] = {
			mem.offset,
		};
		device->BindVertexBuffers(vbs, 0, arraysize(vbs), strides, offsets, cmd);

		XMMATRIX mat_no_localrot = XMMatrixScaling(dist, dist, dist) * XMMatrixTranslationFromVector(transform.GetPositionV()) * VP;
		XMStoreFloat4x4(&sb.g_xTransform,
			XMMatrixRotationY(XM_PIDIV2) *
			XMMatrixInverse(nullptr, XMMatrixLookToLH(XMVectorZero(), XMVector3Normalize(transform.GetPositionV() - camera.GetEye()), camera.GetUp())) *
			mat_no_localrot
		);
		sb.g_xColor = state == TRANSLATOR_XYZ ? highlight_color : XMFLOAT4(1, 1, 1, 0.5f);
		sb.g_xColor.w *= tool_opacity;
		device->BindDynamicConstantBuffer(sb, CBSLOT_RENDERER_MISC, cmd);
		device->Draw(vertexCount, 0, cmd);
	}

	// Scaling box:
	if (isScalator)
	{
		const XMMATRIX R = XMLoadFloat3x3(&box_rotation);

		// Lines are camera facing quads with constant width on screen:
		auto bold_line = [&](const XMVECTOR& A, const XMVECTOR& B, Vertex* dst, float width = 0.2f, const XMFLOAT4& color = XMFLOAT4(1, 1, 1, 1)) {
			const XMVECTOR side = XMVector3Normalize(XMVector3Cross(B - A, camera.GetAt()));
			const XMVECTOR offset_a = side * GetBoxHandleSize(A, camera) * width;
			const XMVECTOR offset_b = side * GetBoxHandleSize(B, camera) * width;
			const XMVECTOR quad[] = { A - offset_a, A + offset_a, B + offset_b, A - offset_a, B + offset_b, B - offset_b };
			for (int i = 0; i < arraysize(quad); ++i)
			{
				XMStoreFloat4(&dst[i].position, XMVectorSetW(quad[i], 1));
				dst[i].color = color;
			}
		};

		// Wire box:
		{
			device->BindPipelineState(&pso_solidpart, cmd);

			constexpr uint32_t max_dashes = 64; // per half edge
			GraphicsDevice::GPUAllocation mem = device->AllocateGPU(sizeof(Vertex) * 6 * max_dashes * 2 * 12, cmd);
			Vertex* dst = (Vertex*)mem.data;
			uint32_t vertexCount = 0;

			const bool dashed = box_handle < 0 && !dragging;
			const bool inside = IsCameraInsideBox(camera);
			const float mins[] = { box_min.x, box_min.y, box_min.z };
			const float maxs[] = { box_max.x, box_max.y, box_max.z };
			for (int axis = 0; axis < 3; ++axis)
			{
				const int u = (axis + 1) % 3;
				const int v = (axis + 2) % 3;
				for (int i = 0; i < 4; ++i)
				{
					// edge along axis, on the corner of u and v sides:
					const int sign_u = (i & 1) ? 1 : -1;
					const int sign_v = (i & 2) ? 1 : -1;
					float a[3], b[3];
					a[axis] = mins[axis];
					b[axis] = maxs[axis];
					a[u] = b[u] = sign_u > 0 ? maxs[u] : mins[u];
					a[v] = b[v] = sign_v > 0 ? maxs[v] : mins[v];
					const XMVECTOR A = XMVector3TransformNormal(XMVectorSet(a[0], a[1], a[2], 0), R);
					const XMVECTOR B = XMVector3TransformNormal(XMVectorSet(b[0], b[1], b[2], 0), R);

					const bool visible = is2D || inside || IsBoxSideFacingCamera(u, sign_u, camera) || IsBoxSideFacingCamera(v, sign_v, camera);
					const XMFLOAT4 color = XMFLOAT4(1, 1, 1, visible ? 1.0f : 0.3f);

					if (!dashed)
					{
						bold_line(A, B, dst + vertexCount, 0.07f, color);
						vertexCount += 6;
						continue;
					}

					const XMVECTOR center = (A + B) * 0.5f;
					const float half_length = XMVectorGetX(XMVector3Length(B - A)) * 0.5f;
					if (half_length <= 0)
						continue;
					const XMVECTOR directions[] = { XMVector3Normalize(B - A), XMVector3Normalize(A - B) };
					for (const XMVECTOR& direction : directions)
					{
						float position = 0;
						for (uint32_t dash = 0; dash < max_dashes && position < half_length; ++dash)
						{
							const float period = GetBoxHandleSize(center + direction * position, camera) * 3;
							const float dash_end = std::min(half_length, position + period * (dash == 0 ? 0.25f : 0.5f)); // the middle dash is shared by both halves
							bold_line(center + direction * position, center + direction * dash_end, dst + vertexCount, 0.07f, color);
							vertexCount += 6;
							position = dash_end + period * 0.5f;
						}
					}
				}
			}

			const GPUBuffer* vbs[] = {
				&mem.buffer,
			};
			constexpr uint32_t strides[] = {
				sizeof(Vertex),
			};
			const uint64_t offsets[] = {
				mem.offset,
			};
			device->BindVertexBuffers(vbs, 0, arraysize(vbs), strides, offsets, cmd);

			XMStoreFloat4x4(&sb.g_xTransform, VP);
			sb.g_xColor = XMFLOAT4(1, 1, 1, 0.75f);
			sb.g_xColor.w *= tool_opacity;
			device->BindDynamicConstantBuffer(sb, CBSLOT_RENDERER_MISC, cmd);
			device->Draw(vertexCount, 0, cmd);
		}

		// Interacted edge or face highlight:
		const BOX_ELEMENT element = box_handle >= 0 ? GetBoxElement(box_handle) : BOX_ELEMENT_NONE;
		if (element == BOX_ELEMENT_EDGE || element == BOX_ELEMENT_FACE)
		{
			device->BindPipelineState(&pso_solidpart, cmd);

			Vertex verts[6 * 5]; // up to 4 bold lines + face quad
			uint32_t vertexCount = 0;
			XMFLOAT4 fill_color = highlight_color;
			if (element == BOX_ELEMENT_EDGE)
			{
				XMVECTOR A, B;
				GetBoxEdge(box_handle, A, B);
				bold_line(A, B, verts);
				vertexCount = 6;
			}
			else
			{
				XMVECTOR corners[4];
				GetBoxFace(box_handle, corners);
				for (int i = 0; i < 4; ++i)
				{
					bold_line(corners[i], corners[(i + 1) % 4], verts + vertexCount);
					vertexCount += 6;
				}
			}

			GraphicsDevice::GPUAllocation mem = device->AllocateGPU(sizeof(verts), cmd);
			std::memcpy(mem.data, verts, sizeof(verts));
			const GPUBuffer* vbs[] = {
				&mem.buffer,
			};
			constexpr uint32_t strides[] = {
				sizeof(Vertex),
			};
			const uint64_t offsets[] = {
				mem.offset,
			};
			device->BindVertexBuffers(vbs, 0, arraysize(vbs), strides, offsets, cmd);

			XMStoreFloat4x4(&sb.g_xTransform, VP);
			sb.g_xColor = highlight_color;
			sb.g_xColor.w *= tool_opacity;
			device->BindDynamicConstantBuffer(sb, CBSLOT_RENDERER_MISC, cmd);
			device->Draw(vertexCount, 0, cmd);

			if (element == BOX_ELEMENT_FACE)
			{
				// Transparent side fill:
				XMVECTOR corners[4];
				GetBoxFace(box_handle, corners);
				const XMVECTOR quad[] = { corners[0], corners[1], corners[2], corners[0], corners[2], corners[3] };
				Vertex quad_verts[arraysize(quad)];
				for (int i = 0; i < arraysize(quad); ++i)
				{
					XMStoreFloat4(&quad_verts[i].position, XMVectorSetW(quad[i], 1));
					quad_verts[i].color = XMFLOAT4(1, 1, 1, 1);
				}
				GraphicsDevice::GPUAllocation mem_quad = device->AllocateGPU(sizeof(quad_verts), cmd);
				std::memcpy(mem_quad.data, quad_verts, sizeof(quad_verts));
				const GPUBuffer* vbs_quad[] = {
					&mem_quad.buffer,
				};
				const uint64_t offsets_quad[] = {
					mem_quad.offset,
				};
				device->BindVertexBuffers(vbs_quad, 0, arraysize(vbs_quad), strides, offsets_quad, cmd);
				sb.g_xColor = highlight_color;
				sb.g_xColor.w = 0.25f * tool_opacity;
				device->BindDynamicConstantBuffer(sb, CBSLOT_RENDERER_MISC, cmd);
				device->Draw(arraysize(quad_verts), 0, cmd);
			}
		}

		// Corners are screen facing circles:
		{
			const XMMATRIX camera_rotation = XMLoadFloat3x3(&cam_tmp.rotationMatrix);
			wi::font::Params fp;
			fp.customRotation = &camera_rotation;
			fp.customProjection = &VP;
			fp.size = 32; // icon font render quality
			fp.h_align = wi::font::WIFALIGN_CENTER;
			fp.v_align = wi::font::WIFALIGN_CENTER;
			fp.shadowColor = wi::Color(0, 0, 0, uint8_t(127 * tool_opacity));
			fp.shadow_softness = 1;
			for (int handle = 0; handle < box_handle_count; ++handle)
			{
				if (GetBoxElement(handle) != BOX_ELEMENT_CORNER)
					continue;
				if (dragging && handle != box_handle)
					continue; // while dragging, only the dragged corner is shown
				if (handle != box_handle && !IsBoxHandleVisible(handle, camera))
					continue; // corners hidden behind the box are not shown, because they can't be picked
				const XMVECTOR P = GetBoxHandlePosition(handle);
				XMStoreFloat3(&fp.position, P);
				fp.scaling = GetBoxHandleSize(P, camera) * 2 / fp.size;
				fp.color = wi::Color::fromFloat4(handle == box_handle ? highlight_color : XMFLOAT4(1, 1, 1, 1));
				fp.color.setA(uint8_t(255 * tool_opacity));
				wi::font::Draw(ICON_SPLINE_NODE, fp, cmd);
			}
		}
	}

	// Origin:
	if (!isRotator && !isScalator)
	{
		device->BindPipelineState(&pso_solidpart, cmd);

		GraphicsDevice::GPUAllocation mem = device->AllocateGPU(sizeof(cubeVerts), cmd);
		std::memcpy(mem.data, cubeVerts, sizeof(cubeVerts));
		const GPUBuffer* vbs[] = {
			&mem.buffer,
		};
		constexpr uint32_t strides[] = {
			sizeof(Vertex),
		};
		const uint64_t offsets[] = {
			mem.offset,
		};
		device->BindVertexBuffers(vbs, 0, arraysize(vbs), strides, offsets, cmd);

		const float os = origin_size * tool_thickness;
		XMStoreFloat4x4(&sb.g_xTransform, XMMatrixScaling(os, os, os) * mat);
		sb.g_xColor = state == TRANSLATOR_XYZ ? highlight_color : XMFLOAT4(0.5f, 0.5f, 0.5f, 1);
		sb.g_xColor.w *= tool_opacity;
		device->BindDynamicConstantBuffer(sb, CBSLOT_RENDERER_MISC, cmd);
		device->Draw(arraysize(cubeVerts), 0, cmd);
	}

	// Planes:
	if (isTranslator)
	{
		// Wire part:
		{
			device->BindPipelineState(&pso_wirepart, cmd);

			const Vertex verts[] = {
				{XMFLOAT4(plane_min,plane_min,0,1), XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(plane_min,plane_max,0,1), XMFLOAT4(1,1,1,1)},

				{XMFLOAT4(plane_min,plane_max,0,1), XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(plane_max,plane_max,0,1), XMFLOAT4(1,1,1,1)},

				{XMFLOAT4(plane_max,plane_max,0,1), XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(plane_max,plane_min,0,1), XMFLOAT4(1,1,1,1)},

				{XMFLOAT4(plane_max,plane_min,0,1), XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(plane_min,plane_min,0,1), XMFLOAT4(1,1,1,1)},
			};
			GraphicsDevice::GPUAllocation mem = device->AllocateGPU(sizeof(verts), cmd);
			std::memcpy(mem.data, verts, sizeof(verts));
			const GPUBuffer* vbs[] = {
				&mem.buffer,
			};
			constexpr uint32_t strides[] = {
				sizeof(Vertex),
			};
			const uint64_t offsets[] = {
				mem.offset,
			};
			device->BindVertexBuffers(vbs, 0, arraysize(vbs), strides, offsets, cmd);

			// xy
			XMStoreFloat4x4(&sb.g_xTransform, matX * GetMirrorMatrix(TRANSLATOR_XY, camera) * mat);
			sb.g_xColor = state == TRANSLATOR_XY ? highlight_color : XMFLOAT4(channel_min, channel_min, 1, 1);
			sb.g_xColor.w *= tool_opacity;
			device->BindDynamicConstantBuffer(sb, CBSLOT_RENDERER_MISC, cmd);
			device->Draw(arraysize(verts), 0, cmd);

			if (!is2D)
			{
				// xz
				XMStoreFloat4x4(&sb.g_xTransform, matZ * GetMirrorMatrix(TRANSLATOR_XZ, camera) * mat);
				sb.g_xColor = state == TRANSLATOR_XZ ? highlight_color : XMFLOAT4(channel_min, 1, channel_min, 1);
				sb.g_xColor.w *= tool_opacity;
				device->BindDynamicConstantBuffer(sb, CBSLOT_RENDERER_MISC, cmd);
				device->Draw(arraysize(verts), 0, cmd);

				// yz
				XMStoreFloat4x4(&sb.g_xTransform, matY * GetMirrorMatrix(TRANSLATOR_YZ, camera) * mat);
				sb.g_xColor = state == TRANSLATOR_YZ ? highlight_color : XMFLOAT4(1, channel_min, channel_min, 1);
				sb.g_xColor.w *= tool_opacity;
				device->BindDynamicConstantBuffer(sb, CBSLOT_RENDERER_MISC, cmd);
				device->Draw(arraysize(verts), 0, cmd);
			}
		}

		// Quad part:
		{
			device->BindPipelineState(&pso_solidpart, cmd);

			const Vertex verts[] = {
				{XMFLOAT4(plane_min,plane_min,0,1), XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(plane_max,plane_min,0,1), XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(plane_max,plane_max,0,1), XMFLOAT4(1,1,1,1)},

				{XMFLOAT4(plane_min,plane_min,0,1), XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(plane_max,plane_max,0,1), XMFLOAT4(1,1,1,1)},
				{XMFLOAT4(plane_min,plane_max,0,1), XMFLOAT4(1,1,1,1)},
			};
			GraphicsDevice::GPUAllocation mem = device->AllocateGPU(sizeof(verts), cmd);
			std::memcpy(mem.data, verts, sizeof(verts));
			const GPUBuffer* vbs[] = {
				&mem.buffer,
			};
			constexpr uint32_t strides[] = {
				sizeof(Vertex),
			};
			const uint64_t offsets[] = {
				mem.offset,
			};
			device->BindVertexBuffers(vbs, 0, arraysize(vbs), strides, offsets, cmd);

			// xy
			XMStoreFloat4x4(&sb.g_xTransform, matX * GetMirrorMatrix(TRANSLATOR_XY, camera) * mat);
			sb.g_xColor = state == TRANSLATOR_XY ? highlight_color : XMFLOAT4(channel_min, channel_min, 1, 0.4f);
			sb.g_xColor.w *= tool_opacity;
			device->BindDynamicConstantBuffer(sb, CBSLOT_RENDERER_MISC, cmd);
			device->Draw(arraysize(verts), 0, cmd);

			if (!is2D)
			{
				// xz
				XMStoreFloat4x4(&sb.g_xTransform, matZ * GetMirrorMatrix(TRANSLATOR_XZ, camera) * mat);
				sb.g_xColor = state == TRANSLATOR_XZ ? highlight_color : XMFLOAT4(channel_min, 1, channel_min, 0.4f);
				sb.g_xColor.w *= tool_opacity;
				device->BindDynamicConstantBuffer(sb, CBSLOT_RENDERER_MISC, cmd);
				device->Draw(arraysize(verts), 0, cmd);

				// yz
				XMStoreFloat4x4(&sb.g_xTransform, matY * GetMirrorMatrix(TRANSLATOR_YZ, camera) * mat);
				sb.g_xColor = state == TRANSLATOR_YZ ? highlight_color : XMFLOAT4(1, channel_min, channel_min, 0.4f);
				sb.g_xColor.w *= tool_opacity;
				device->BindDynamicConstantBuffer(sb, CBSLOT_RENDERER_MISC, cmd);
				device->Draw(arraysize(verts), 0, cmd);
			}
		}
	}


	// Axis texts:
	if (!isRotator && !isScalator && !isLocalSpace)
	{
		char TEXT[3];
		XMMATRIX R = XMLoadFloat3x3(&camera.rotationMatrix);

		wi::font::Params params;
		params.v_align = wi::font::WIFALIGN_CENTER;
		params.h_align = wi::font::WIFALIGN_CENTER;
		params.scaling = 0.04f * dist;
		params.customProjection = &VP;
		params.customRotation = &R;
		params.shadowColor = wi::Color(0, 0, 0, uint8_t(127 * tool_opacity));
		params.shadow_softness = 0.8f;
		XMVECTOR pos = transform.GetPositionV();

		float darken = 1;
		darken = camera.Eye.x < transform.translation_local.x ? tool_darken_negative_axes : 1;
		params.color = wi::Color::fromFloat4(XMFLOAT4(darken, channel_min * darken, channel_min * darken, tool_opacity));
		XMStoreFloat3(&params.position, pos + XMVector3Transform(XMVectorSet(axis_length + 0.5f, 0, 0, 0) * dist, GetMirrorMatrix(TRANSLATOR_X, camera)));
		std::memset(TEXT, 0, sizeof(TEXT));
		WriteAxisText(TRANSLATOR_X, camera, TEXT);
		wi::font::Draw(TEXT, strlen(TEXT), params, cmd);

		darken = camera.Eye.y < transform.translation_local.y ? tool_darken_negative_axes : 1;
		params.color = wi::Color::fromFloat4(XMFLOAT4(channel_min * darken, darken, channel_min * darken, tool_opacity));
		XMStoreFloat3(&params.position, pos + XMVector3Transform(XMVectorSet(0, axis_length + 0.5f, 0, 0) * dist, GetMirrorMatrix(TRANSLATOR_Y, camera)));
		std::memset(TEXT, 0, sizeof(TEXT));
		WriteAxisText(TRANSLATOR_Y, camera, TEXT);
		wi::font::Draw(TEXT, strlen(TEXT), params, cmd);

		if (!is2D)
		{
			darken = camera.Eye.z < transform.translation_local.z ? tool_darken_negative_axes : 1;
			params.color = wi::Color::fromFloat4(XMFLOAT4(channel_min * darken, channel_min * darken, darken, tool_opacity));
			XMStoreFloat3(&params.position, pos + XMVector3Transform(XMVectorSet(0, 0, axis_length + 0.5f, 0) * dist, GetMirrorMatrix(TRANSLATOR_Z, camera)));
			std::memset(TEXT, 0, sizeof(TEXT));
			WriteAxisText(TRANSLATOR_Z, camera, TEXT);
			wi::font::Draw(TEXT, strlen(TEXT), params, cmd);
		}
	}


	// Dragging visualizer:
	if (dragging)
	{
		if (isTranslator)
		{
			// Origin circle:
			{
				device->BindPipelineState(&pso_solidpart, cmd);

				constexpr uint32_t segmentCount = 36;
				constexpr uint32_t vertexCount = segmentCount * 3;
				GraphicsDevice::GPUAllocation mem = device->AllocateGPU(sizeof(Vertex) * vertexCount, cmd);

				uint8_t* dst = (uint8_t*)mem.data;
				for (uint32_t i = 0; i < segmentCount; ++i)
				{
					const float angle0 = (float)i / (float)segmentCount * XM_2PI;
					const float angle1 = (float)(i + 1) / (float)segmentCount * XM_2PI;

					const float radius = 0.2f * dist;
					const Vertex verts[] = {
						{XMFLOAT4(0, 0, 0, 1), XMFLOAT4(1,1,1,1)},
						{XMFLOAT4(0, std::cos(angle0) * radius, std::sin(angle0) * radius, 1), XMFLOAT4(1,1,1,1)},
						{XMFLOAT4(0, std::cos(angle1) * radius, std::sin(angle1) * radius, 1), XMFLOAT4(1,1,1,1)},
					};
					std::memcpy(dst, verts, sizeof(verts));
					dst += sizeof(verts);
				}

				const GPUBuffer* vbs[] = {
					&mem.buffer,
				};
				constexpr uint32_t strides[] = {
					sizeof(Vertex),
				};
				const uint64_t offsets[] = {
					mem.offset,
				};
				device->BindVertexBuffers(vbs, 0, arraysize(vbs), strides, offsets, cmd);

				XMStoreFloat4x4(&sb.g_xTransform,
					XMMatrixRotationY(XM_PIDIV2)*
					XMMatrixInverse(nullptr, XMMatrixLookToLH(XMVectorZero(), XMVector3Normalize(transform_start.GetPositionV() - camera.GetEye()), camera.GetUp()))*
					XMMatrixTranslationFromVector(transform_start.GetPositionV())*
					VP
				);
				sb.g_xColor = XMFLOAT4(1, 1, 1, 0.5f);
				sb.g_xColor.w *= tool_opacity;
				device->BindDynamicConstantBuffer(sb, CBSLOT_RENDERER_MISC, cmd);
				device->Draw(vertexCount, 0, cmd);
			}

			// Line:
			{
				device->BindPipelineState(&pso_wirepart, cmd);
				const Vertex verts[] = {
					{XMFLOAT4(transform_start.translation_local.x, transform_start.translation_local.y, transform_start.translation_local.z, 1), XMFLOAT4(1,1,1,1)},
					{XMFLOAT4(transform.translation_local.x, transform.translation_local.y, transform.translation_local.z, 1), XMFLOAT4(1,1,1,1)},
				};
				GraphicsDevice::GPUAllocation mem = device->AllocateGPU(sizeof(verts), cmd);
				std::memcpy(mem.data, verts, sizeof(verts));
				const GPUBuffer* vbs[] = {
					&mem.buffer,
				};
				constexpr uint32_t strides[] = {
					sizeof(Vertex),
				};
				const uint64_t offsets[] = {
					mem.offset,
				};
				device->BindVertexBuffers(vbs, 0, arraysize(vbs), strides, offsets, cmd);

				XMStoreFloat4x4(&sb.g_xTransform, VP);
				sb.g_xColor = XMFLOAT4(1, 1, 1, 1);
				sb.g_xColor.w *= tool_opacity;
				device->BindDynamicConstantBuffer(sb, CBSLOT_RENDERER_MISC, cmd);
				device->Draw(arraysize(verts), 0, cmd);
			}
		}
		else if (isRotator)
		{
			device->BindPipelineState(&pso_solidpart, cmd);

			constexpr uint32_t segmentCount = 90;
			constexpr uint32_t vertexCount = segmentCount * 3;
			GraphicsDevice::GPUAllocation mem = device->AllocateGPU(sizeof(Vertex) * vertexCount, cmd);

			switch (state)
			{
			case Translator::TRANSLATOR_X:
				XMStoreFloat4x4(&sb.g_xTransform, matX * mat);
				break;
			case Translator::TRANSLATOR_Y:
				XMStoreFloat4x4(&sb.g_xTransform, matY * mat);
				break;
			case Translator::TRANSLATOR_Z:
				XMStoreFloat4x4(&sb.g_xTransform, matZ * mat);
				break;
			case Translator::TRANSLATOR_XYZ:
				XMStoreFloat4x4(&sb.g_xTransform,
					XMMatrixRotationY(XM_PIDIV2) *
					XMMatrixInverse(nullptr, XMMatrixLookToLH(XMVectorZero(), XMVector3Normalize(transform.GetPositionV() - camera.GetEye()), camera.GetUp())) *
					mat
				);
				break;
			default:
				break;
			}

			uint8_t* dst = (uint8_t*)mem.data;
			for (uint32_t i = 0; i < segmentCount; ++i)
			{
				const float angle0 = (float)i / (float)segmentCount * angle + angle_start;
				const float angle1 = (float)(i + 1) / (float)segmentCount * angle + angle_start;

				const float radius = state == TRANSLATOR_XYZ ? (circle2_radius - circle2_width * tool_thickness) : (circle_radius - circle_width * tool_thickness);
				const Vertex verts[] = {
					{XMFLOAT4(0, 0, 0, 1), XMFLOAT4(1,1,1,1)},
					{XMFLOAT4(0, std::cos(angle0) * radius, std::sin(angle0) * radius, 1), XMFLOAT4(1,1,1,1)},
					{XMFLOAT4(0, std::cos(angle1) * radius, std::sin(angle1) * radius, 1), XMFLOAT4(1,1,1,1)},
				};
				std::memcpy(dst, verts, sizeof(verts));
				dst += sizeof(verts);
			}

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

			sb.g_xColor = XMFLOAT4(1, 1, 1, 0.5f);
			sb.g_xColor.w *= tool_opacity;
			device->BindDynamicConstantBuffer(sb, CBSLOT_RENDERER_MISC, cmd);
			device->Draw(vertexCount, 0, cmd);
		}

		wi::font::Params params;
		params.posX = currentMouse.x - 20;
		params.posY = currentMouse.y + 20;
		params.v_align = wi::font::WIFALIGN_TOP;
		params.h_align = wi::font::WIFALIGN_RIGHT;
		params.scaling = 0.8f;
		params.shadowColor = wi::Color::Black();

		char text[256] = {};

		if (isTranslator)
		{
			snprintf(text, arraysize(text), "Offset = %.2f, %.2f, %.2f", transform.translation_local.x - transform_start.translation_local.x, transform.translation_local.y - transform_start.translation_local.y, transform.translation_local.z - transform_start.translation_local.z);
		}
		if (isRotator)
		{
			switch (state)
			{
			case Translator::TRANSLATOR_X:
				snprintf(text, arraysize(text), "Axis = X\nAngle = %.2f degrees", wi::math::RadiansToDegrees(angle));
				break;
			case Translator::TRANSLATOR_Y:
				snprintf(text, arraysize(text), "Axis = Y\nAngle = %.2f degrees", wi::math::RadiansToDegrees(angle));
				break;
			case Translator::TRANSLATOR_Z:
				snprintf(text, arraysize(text), "Axis = Z\nAngle = %.2f degrees", wi::math::RadiansToDegrees(angle));
				break;
			case Translator::TRANSLATOR_XYZ:
				snprintf(text, arraysize(text), "Axis = Screen\nAngle = %.2f degrees", wi::math::RadiansToDegrees(angle));
				break;
			default:
				break;
			}
		}
		if (isScalator)
		{
			snprintf(text, arraysize(text), "Scaling = %.2f, %.2f, %.2f\nSize = %.2f, %.2f, %.2f", box_scale.x, box_scale.y, box_scale.z, box_max.x - box_min.x, box_max.y - box_min.y, box_max.z - box_min.z);
		}
		params.shadowColor.setA(uint8_t(tool_opacity * 255.0f));
		params.color.setA(uint8_t(tool_opacity * 255.0f));
		wi::font::Draw(text, params, cmd);
	}

	device->EventEnd(cmd);
}

void Translator::PreTranslate()
{
	const Scene& scene = *this->scene;

	if (!dragging)
	{
		transform.ClearTransform();
	}
	has_selected_transform = false;

	// Find the center of all the entities that are selected:
	XMVECTOR centerV = XMVectorSet(0, 0, 0, 0);
	float count = 0;
	for (Entity entity : selectedEntitiesLookup)
	{
		TransformComponent* transform = scene.transforms.GetComponent(entity);
		if (transform != nullptr)
		{
			transform->UpdateTransform();
			centerV = XMVectorAdd(centerV, transform->GetPositionV());
			count += 1.0f;
			has_selected_transform = true;
		}
	}

	if (!has_selected_transform)
		return;

	// Offset translator to center position and perform attachments:
	if (count > 0)
	{
		centerV /= count;
		XMStoreFloat3(&transform.translation_local, centerV);
		transform.SetDirty();
		transform.UpdateTransform();
	}

	// translator "bind matrix"
	const XMMATRIX B = XMMatrixInverse(nullptr, XMLoadFloat4x4(&transform.world));

	matrices_current.clear();
	for (const auto& x : selectedEntitiesNonRecursive)
	{
		const TransformComponent* transform_selected = scene.transforms.GetComponent(x);
		if (transform_selected != nullptr)
		{
			XMFLOAT4X4 m;
			XMStoreFloat4x4(&m, XMLoadFloat4x4(&transform_selected->world) * B);
			matrices_current.push_back(m);
		}
	}
}
void Translator::PostTranslate() const
{
	const Scene& scene = *this->scene;

	int i = 0;
	for (auto& x : selectedEntitiesNonRecursive)
	{
		TransformComponent* transform_selected = scene.transforms.GetComponent(x);
		if (transform_selected != nullptr)
		{
			const XMFLOAT4X4& m = matrices_current[i++];

			XMMATRIX W = XMLoadFloat4x4(&m);
			const XMMATRIX W_parent = XMLoadFloat4x4(&transform.world);
			W = W * W_parent;
			XMStoreFloat4x4(&transform_selected->world, W);

			// selected to world space:
			transform_selected->ApplyTransform();

			// selected to parent local space (if has parent):
			const HierarchyComponent* hier = scene.hierarchy.GetComponent(x);
			if (hier != nullptr)
			{
				const TransformComponent* transform_parent = scene.transforms.GetComponent(hier->parentID);
				if (transform_parent != nullptr)
				{
					transform_selected->MatrixTransform(XMMatrixInverse(nullptr, XMLoadFloat4x4(&transform_parent->world)));
				}
			}
		}
	}
}

void Translator::UpdateBox()
{
	const Scene& scene = *this->scene;

	const XMMATRIX R = GetLocalRotation();
	XMStoreFloat3x3(&box_rotation, R);
	const XMMATRIX R_inverse = XMMatrixTranspose(R);

	XMVECTOR _min = XMVectorReplicate(std::numeric_limits<float>::max());
	XMVECTOR _max = XMVectorReplicate(std::numeric_limits<float>::lowest());
	auto add_point = [&](const XMVECTOR& P) {
		const XMVECTOR P_box = XMVector3TransformNormal(P, R_inverse);
		_min = XMVectorMin(_min, P_box);
		_max = XMVectorMax(_max, P_box);
	};
	auto add_aabb = [&](const AABB& aabb, const XMMATRIX& W) {
		if (!aabb.IsValid())
			return false;
		for (int i = 0; i < 8; ++i)
		{
			const XMFLOAT3 corner = aabb.corner(i);
			add_point(XMVector3Transform(XMLoadFloat3(&corner), W));
		}
		return true;
	};
	auto add_entity = [&](Entity entity) {
		bool found = false;
		if (scene.objects.Contains(entity))
		{
			const size_t index = scene.objects.GetIndex(entity);
			const ObjectComponent& object = scene.objects[index];
			const MeshComponent* mesh = scene.meshes.GetComponent(object.meshID);
			if (mesh != nullptr && !mesh->IsSkinned() && !scene.softbodies.Contains(object.meshID) && index < scene.matrix_objects.size())
			{
				// Mesh bounds in object space give tight box in local space mode too:
				found |= add_aabb(mesh->aabb, XMLoadFloat4x4(&scene.matrix_objects[index]));
			}
			if (!found && index < scene.aabb_objects.size())
			{
				found |= add_aabb(scene.aabb_objects[index], XMMatrixIdentity());
			}
		}
		if (scene.lights.Contains(entity))
		{
			const size_t index = scene.lights.GetIndex(entity);
			if (scene.lights[index].GetType() != LightComponent::DIRECTIONAL && index < scene.aabb_lights.size()) // directional light bounds are huge
			{
				found |= add_aabb(scene.aabb_lights[index], XMMatrixIdentity());
			}
		}
		if (scene.decals.Contains(entity))
		{
			const size_t index = scene.decals.GetIndex(entity);
			if (index < scene.aabb_decals.size())
			{
				found |= add_aabb(scene.aabb_decals[index], XMMatrixIdentity());
			}
		}
		if (scene.probes.Contains(entity))
		{
			const size_t index = scene.probes.GetIndex(entity);
			if (index < scene.aabb_probes.size())
			{
				found |= add_aabb(scene.aabb_probes[index], XMMatrixIdentity());
			}
		}
		if (!found)
		{
			const TransformComponent* transform_selected = scene.transforms.GetComponent(entity);
			if (transform_selected != nullptr)
			{
				add_point(transform_selected->GetPositionV());
			}
		}
	};

	// Selected entities and all their descendants are included in the box:
	for (Entity entity : selectedEntitiesLookup)
	{
		add_entity(entity);
	}
	for (size_t i = 0; i < scene.hierarchy.GetCount(); ++i)
	{
		const Entity entity = scene.hierarchy.GetEntity(i);
		if (selectedEntitiesLookup.count(entity) > 0)
			continue;
		Entity parent = scene.hierarchy[i].parentID;
		while (parent != INVALID_ENTITY)
		{
			if (selectedEntitiesLookup.count(parent) > 0)
			{
				add_entity(entity);
				break;
			}
			const HierarchyComponent* parent_hierarchy = scene.hierarchy.GetComponent(parent);
			parent = parent_hierarchy != nullptr ? parent_hierarchy->parentID : INVALID_ENTITY;
		}
	}

	if (XMVectorGetX(_min) > XMVectorGetX(_max))
	{
		// nothing was found, use the translator position
		_min = _max = XMVector3TransformNormal(transform.GetPositionV(), R_inverse);
	}
	XMStoreFloat3(&box_min, _min);
	XMStoreFloat3(&box_max, _max);

	// Flat axes are inflated so that handles don't overlap, and they will be scaled around the center:
	float* mins[] = { &box_min.x, &box_min.y, &box_min.z };
	float* maxs[] = { &box_max.x, &box_max.y, &box_max.z };
	for (int i = 0; i < 3; ++i)
	{
		box_flat[i] = (*maxs[i] - *mins[i]) < 0.001f;
		if (box_flat[i])
		{
			const float center = (*mins[i] + *maxs[i]) * 0.5f;
			*mins[i] = center - dist;
			*maxs[i] = center + dist;
		}
	}
}
Translator::BOX_ELEMENT Translator::GetBoxElement(int handle) const
{
	if (handle < 0 || handle >= box_handle_count || handle == box_handle_center)
		return BOX_ELEMENT_NONE;
	const XMINT3 dir = GetBoxHandleDirection(handle);
	if (is2D)
	{
		if (dir.z != 0)
			return BOX_ELEMENT_NONE; // 2D mode can only scale on XY
		return (std::abs(dir.x) + std::abs(dir.y)) == 2 ? BOX_ELEMENT_CORNER : BOX_ELEMENT_EDGE;
	}
	switch (std::abs(dir.x) + std::abs(dir.y) + std::abs(dir.z))
	{
	case 3:
		return BOX_ELEMENT_CORNER;
	case 2:
		return BOX_ELEMENT_EDGE;
	default:
		return BOX_ELEMENT_FACE;
	}
}
void Translator::GetBoxEdge(int handle, XMVECTOR& A, XMVECTOR& B) const
{
	const XMINT3 dir = GetBoxHandleDirection(handle);
	const XMMATRIX R = XMLoadFloat3x3(&box_rotation);
	XMFLOAT3 a = box_min;
	XMFLOAT3 b = box_max;
	float* pa[] = { &a.x, &a.y, &a.z };
	float* pb[] = { &b.x, &b.y, &b.z };
	const int dirs[] = { dir.x, dir.y, dir.z };
	for (int i = 0; i < 3; ++i)
	{
		const bool along = dirs[i] == 0 && !(is2D && i == 2);
		if (!along)
		{
			const float value = dirs[i] > 0 ? *pb[i] : (dirs[i] < 0 ? *pa[i] : (*pa[i] + *pb[i]) * 0.5f);
			*pa[i] = value;
			*pb[i] = value;
		}
	}
	A = XMVector3TransformNormal(XMLoadFloat3(&a), R);
	B = XMVector3TransformNormal(XMLoadFloat3(&b), R);
}
void Translator::GetBoxFace(int handle, XMVECTOR corners[4]) const
{
	const XMINT3 dir = GetBoxHandleDirection(handle);
	const XMMATRIX R = XMLoadFloat3x3(&box_rotation);
	const int dirs[] = { dir.x, dir.y, dir.z };
	const float mins[] = { box_min.x, box_min.y, box_min.z };
	const float maxs[] = { box_max.x, box_max.y, box_max.z };
	int axis = 0;
	while (dirs[axis] == 0)
		axis++;
	const int u = (axis + 1) % 3;
	const int v = (axis + 2) % 3;
	const float uv[4][2] = { {0,0}, {1,0}, {1,1}, {0,1} };
	for (int i = 0; i < 4; ++i)
	{
		float p[3];
		p[axis] = dirs[axis] > 0 ? maxs[axis] : mins[axis];
		p[u] = uv[i][0] > 0 ? maxs[u] : mins[u];
		p[v] = uv[i][1] > 0 ? maxs[v] : mins[v];
		corners[i] = XMVector3TransformNormal(XMVectorSet(p[0], p[1], p[2], 0), R);
	}
}
XMVECTOR Translator::GetBoxHandlePosition(int handle) const
{
	const XMINT3 dir = GetBoxHandleDirection(handle);
	const XMVECTOR _min = XMLoadFloat3(&box_min);
	const XMVECTOR _max = XMLoadFloat3(&box_max);
	const XMVECTOR center = (_min + _max) * 0.5f;
	const XMVECTOR extent = (_max - _min) * 0.5f;
	const XMVECTOR P_box = center + extent * XMVectorSet((float)dir.x, (float)dir.y, (float)dir.z, 0);
	return XMVector3TransformNormal(P_box, XMLoadFloat3x3(&box_rotation));
}
float Translator::GetBoxHandleSize(const XMVECTOR& position, const wi::scene::CameraComponent& camera) const
{
	const float screen_dist = is2D ? (camera.ortho_vertical_size * 0.025f) : std::max(XMVectorGetX(XMVector3Length(position - camera.GetEye())) * 0.05f, 0.0001f) * tool_scale;
	return screen_dist * 0.35f * tool_thickness;
}
bool Translator::IsCameraInsideBox(const wi::scene::CameraComponent& camera) const
{
	if (camera.IsOrtho())
		return false;
	XMFLOAT3 eye;
	XMStoreFloat3(&eye, XMVector3TransformNormal(camera.GetEye(), XMMatrixTranspose(XMLoadFloat3x3(&box_rotation))));
	return
		eye.x > box_min.x && eye.x < box_max.x &&
		eye.y > box_min.y && eye.y < box_max.y &&
		eye.z > box_min.z && eye.z < box_max.z;
}
bool Translator::IsBoxSideFacingCamera(int axis, int sign, const wi::scene::CameraComponent& camera) const
{
	const XMMATRIX R = XMLoadFloat3x3(&box_rotation);
	float n[3] = {};
	n[axis] = (float)sign;
	const XMVECTOR N = XMVector3TransformNormal(XMVectorSet(n[0], n[1], n[2], 0), R);
	if (camera.IsOrtho())
	{
		return XMVectorGetX(XMVector3Dot(N, camera.GetAt())) < 0;
	}
	const float mins[] = { box_min.x, box_min.y, box_min.z };
	const float maxs[] = { box_max.x, box_max.y, box_max.z };
	float p[3];
	for (int i = 0; i < 3; ++i)
	{
		p[i] = (mins[i] + maxs[i]) * 0.5f;
	}
	p[axis] = sign > 0 ? maxs[axis] : mins[axis];
	const XMVECTOR P = XMVector3TransformNormal(XMVectorSet(p[0], p[1], p[2], 0), R);
	return XMVectorGetX(XMVector3Dot(N, camera.GetEye() - P)) > 0;
}
bool Translator::IsBoxHandleVisible(int handle, const wi::scene::CameraComponent& camera) const
{
	const BOX_ELEMENT element = GetBoxElement(handle);
	if (element == BOX_ELEMENT_NONE)
		return false;
	if (is2D)
		return true; // the box is seen from the front, everything is visible
	if (IsCameraInsideBox(camera))
		return element != BOX_ELEMENT_FACE; // from inside the sides are not interactive, so the objects inside can be selected
	// Visible if it is on any side that faces the camera:
	const XMINT3 dir = GetBoxHandleDirection(handle);
	return
		(dir.x != 0 && IsBoxSideFacingCamera(0, dir.x, camera)) ||
		(dir.y != 0 && IsBoxSideFacingCamera(1, dir.y, camera)) ||
		(dir.z != 0 && IsBoxSideFacingCamera(2, dir.z, camera));
}

XMMATRIX Translator::GetMirrorMatrix(TRANSLATOR_STATE state, const CameraComponent& camera) const
{
	XMMATRIX mirror = XMMatrixIdentity();

	if (isRotator || isLocalSpace)
		return mirror;

	switch (state)
	{
	case Translator::TRANSLATOR_X:
		if (camera.Eye.x < transform.translation_local.x)
		{
			mirror *= XMMatrixScaling(-1, 1, 1);
		}
		break;
	case Translator::TRANSLATOR_Y:
		if (camera.Eye.y < transform.translation_local.y)
		{
			mirror *= XMMatrixScaling(1, -1, 1);
		}
		break;
	case Translator::TRANSLATOR_Z:
		if (camera.Eye.z < transform.translation_local.z)
		{
			mirror *= XMMatrixScaling(1, 1, -1);
		}
		break;
	case Translator::TRANSLATOR_XY:
		if (camera.Eye.x < transform.translation_local.x)
		{
			mirror *= XMMatrixScaling(-1, 1, 1);
		}
		if (camera.Eye.y < transform.translation_local.y)
		{
			mirror *= XMMatrixScaling(1, -1, 1);
		}
		break;
	case Translator::TRANSLATOR_XZ:
		if (camera.Eye.x < transform.translation_local.x)
		{
			mirror *= XMMatrixScaling(-1, 1, 1);
		}
		if (camera.Eye.z < transform.translation_local.z)
		{
			mirror *= XMMatrixScaling(1, 1, -1);
		}
		break;
	case Translator::TRANSLATOR_YZ:
		if (camera.Eye.y < transform.translation_local.y)
		{
			mirror *= XMMatrixScaling(1, -1, 1);
		}
		if (camera.Eye.z < transform.translation_local.z)
		{
			mirror *= XMMatrixScaling(1, 1, -1);
		}
		break;
	default:
		break;
	}

	return mirror;
}
void Translator::WriteAxisText(TRANSLATOR_STATE axis, const wi::scene::CameraComponent& camera, char* text) const
{
	switch (axis)
	{
	case Translator::TRANSLATOR_X:
		if (camera.Eye.x < transform.translation_local.x)
		{
			std::memcpy(text, "-X", 2);
		}
		else
		{
			std::memcpy(text, "X", 1);
		}
		break;
	case Translator::TRANSLATOR_Y:
		if (camera.Eye.y < transform.translation_local.y)
		{
			std::memcpy(text, "-Y", 2);
		}
		else
		{
			std::memcpy(text, "Y", 1);
		}
		break;
	case Translator::TRANSLATOR_Z:
		if (camera.Eye.z < transform.translation_local.z)
		{
			std::memcpy(text, "-Z", 2);
		}
		else
		{
			std::memcpy(text, "Z", 1);
		}
		break;
	default:
		break;
	}
}

XMMATRIX Translator::GetLocalRotation() const
{
	if (!isLocalSpace || selected.empty())
		return XMMatrixIdentity();

	// Get the rotation from the first selected entity with a transform
	for (const auto& x : selected)
	{
		const TransformComponent* transform_selected = scene->transforms.GetComponent(x.entity);
		if (transform_selected != nullptr)
		{
			XMMATRIX rotation = XMMatrixRotationQuaternion(XMLoadFloat4(&transform_selected->rotation_local));

			const HierarchyComponent* hierarchy_component = scene->hierarchy.GetComponent(x.entity);
			Entity parent = hierarchy_component != nullptr ? hierarchy_component->parentID : INVALID_ENTITY;
			while (parent != INVALID_ENTITY)
			{
				const TransformComponent* parent_transform = scene->transforms.GetComponent(parent);
				if (parent_transform != nullptr)
				{
					rotation = rotation * XMMatrixRotationQuaternion(XMLoadFloat4(&parent_transform->rotation_local));
				}
				const HierarchyComponent* parent_hierarchy = scene->hierarchy.GetComponent(parent);
				parent = parent_hierarchy != nullptr ? parent_hierarchy->parentID : INVALID_ENTITY;
			}

			return rotation;
		}
	}
	return XMMatrixIdentity();
}

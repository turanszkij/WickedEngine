#include "globals.hlsli"

static const float DEFORM_VERTEX_RADIUS = 0.1;
static const float DEFORM_PUSH_FALLOFF = 2.0;
static const float DEFORM_BLEND_SPEED = 12.0;
static const float DEFORM_RIM_WIDTH_SCALE = 1.0;
static const float DEFORM_RIM_HEIGHT_SCALE = 0.6;

PUSHCONSTANT(push, DeformUpdatePushConstants);

[numthreads(64, 1, 1)]
void main(uint3 DTid : SV_DispatchThreadID)
{
	const uint vertexID = DTid.x;
	if (vertexID >= push.vertexCount)
		return;

	float4 pos_wind = 0;
	if (push.vb_pos_wind >= 0)
	{
		pos_wind = bindless_buffers_float4[descriptor_index(push.vb_pos_wind)][vertexID];
	}

	float3 pos = pos_wind.xyz;
	if (any(push.aabb_min) || any(push.aabb_max))
	{
		pos = lerp(push.aabb_min, push.aabb_max, pos);
	}

	float3 deform_up = float3(0, 1, 0);
	float current = 0.0;
	if (push.deform_uav >= 0)
	{
		RWByteAddressBuffer deform_buffer = bindless_rwbuffers[descriptor_index(push.deform_uav)];
		current = asfloat(deform_buffer.Load(vertexID * 4));

		if (push.instanceID != ~0u)
		{
			ShaderMeshInstance inst = load_instance(push.instanceID);
			const float4x4 world = inst.transform.GetMatrix();
			const float3 rest_world = mul(world, float4(pos, 1)).xyz;

			// world to local space UP:
			float3 r0 = world[0].xyz;
			float3 r1 = world[1].xyz;
			float3 r2 = world[2].xyz;
			float3 c = cross(r2, r0);
			float d = dot(r1, c);
			deform_up = abs(d) > 0.001 ? (c / d) : float3(0, 1, 0);

			float target = current;
			bool hit = false;

			for (uint i = forces().first_item(); i < forces().end_item(); ++i)
			{
				ShaderEntity entity = load_entity(i);

				[branch]
				if ((entity.layerMask & inst.layerMask) == 0)
					continue;

				const uint type = entity.GetType();
				if (type != ENTITY_TYPE_COLLIDER_CAPSULE && type != ENTITY_TYPE_COLLIDER_SPHERE)
					continue;

				const float radius = entity.GetRange();
				if (radius <= 0.0001)
					continue;

				float3 closest = entity.position;
				if (type == ENTITY_TYPE_COLLIDER_CAPSULE)
				{
					float3 A = entity.position;
					float3 B = entity.GetColliderTip();
					float3 AB = B - A;
					float ab_len = length(AB);
					if (ab_len > radius * 2.0)
					{
						float3 dir = AB / ab_len;
						A += dir * radius;
						B -= dir * radius;
					}
					else
					{
						float3 mid = (A + B) * 0.5;
						A = mid;
						B = mid;
					}

					float2 segment_xz = B.xz - A.xz;
					float segment_len2 = dot(segment_xz, segment_xz);
					float t = segment_len2 > 0.001 ? saturate(dot(rest_world.xz - A.xz, segment_xz) / segment_len2) : 0.0;
					closest = lerp(A, B, t);
				}

				const float effective_radius = radius + DEFORM_VERTEX_RADIUS;
				const float rim_width = effective_radius * DEFORM_RIM_WIDTH_SCALE;
				const float rim_height = effective_radius * DEFORM_RIM_HEIGHT_SCALE;

				float d_xz = length(rest_world.xz - closest.xz);
				if (d_xz >= effective_radius + rim_width)
					continue;

				float capsule_bottom_y = closest.y - sqrt(max(0.0, effective_radius * effective_radius - min(d_xz, effective_radius) * min(d_xz, effective_radius)));
				float capsule_top_y = closest.y + effective_radius;

				if (capsule_bottom_y < rest_world.y && capsule_top_y > rest_world.y - 2.0)
				{
					if (d_xz < effective_radius)
					{
						// Push vertex just below the collider with smooth radial falloff:
						float r_norm = d_xz / effective_radius;
						float falloff_start = 1.0 - saturate(DEFORM_PUSH_FALLOFF);
						float push_falloff = DEFORM_PUSH_FALLOFF > 1e-4 ? (1.0 - smoothstep(falloff_start, 1.0, r_norm)) : 1.0;
						float desired_offset = (capsule_bottom_y - rest_world.y) * push_falloff;
						if (desired_offset < target)
						{
							target = desired_offset;
							hit = true;
						}
					}
					else if (rim_width > 1e-4)
					{
						// Small upward rim protruding slightly at deform edges:
						float rim_t = (d_xz - effective_radius) / rim_width;
						float rim_profile = sin(rim_t * PI);
						float penetration = saturate((rest_world.y - (closest.y - effective_radius)) / max(effective_radius, 0.05));
						float desired_rim = rim_height * rim_profile * penetration;
						if (current >= 0.0 && target >= 0.0 && desired_rim > target)
						{
							target = desired_rim;
							hit = true;
						}
					}
				}
			}

			// Blend deformation:
			if (hit)
			{
				const float dt = GetDeltaTime();
				const float alpha = saturate(1.0 - exp(-dt * DEFORM_BLEND_SPEED));
				current = lerp(current, target, alpha);
				deform_buffer.Store(vertexID * 4, asuint(current));
			}
		}
	}

	pos += deform_up * current;

	if (push.so_pos >= 0)
	{
		bindless_rwbuffers_float4[descriptor_index(push.so_pos)][vertexID] = float4(pos, 0);
	}
}

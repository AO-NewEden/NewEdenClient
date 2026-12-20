// SPDX-License-Identifier: GPL-3.0-only
// Draws the spray where waves hit rocks and steep shores. Every instance is one puff that starts at
// a place on the shore each time a wave arrives there.
//
// INSTANCE_CUSTOM: the shore's steepness, the depth before it, and two random numbers.
shader_type spatial;
render_mode cull_disabled, world_vertex_coords, depth_draw_never, shadows_disabled;

#include "res://surf.gdshaderinc"

varying float strength;
varying vec2 look; // so that no two puffs look the same

void vertex()
{
	vec3 start = MODEL_MATRIX[3].xyz;
	float phase = wave_phase(start.xz, 0.0);
	float age = fract(phase) * wave_period - INSTANCE_CUSTOM.w * 0.35;
	float force = wave_size(floor(phase), start.xz) * smoothstep(0.45, 1.1, INSTANCE_CUSTOM.x)
			* clamp(INSTANCE_CUSTOM.y, 0.3, 1.0) * wave_height;

	// Thrown up and back out to sea, then it falls like everything else.
	float sea = sea_at(start.xz).g;
	vec2 seaward = vec2(sea_at(start.xz + vec2(2.0, 0.0)).g - sea,
			sea_at(start.xz + vec2(0.0, 2.0)).g - sea) / 2.0;
	float up = sqrt(force) * mix(3.0, 9.0, INSTANCE_CUSTOM.z);
	float life = max(up * 2.0 / 9.81, 0.01);
	float part = age / life;
	bool visible = part > 0.0 && part < 1.0 && force > 0.15
			&& distance(start, CAMERA_POSITION_WORLD) < 500.0;

	vec3 middle = start + vec3(seaward.x, 0.0, seaward.y) * mix(-0.5, 2.0, INSTANCE_CUSTOM.w) * age
			+ vec3(0.0, up * age - 4.905 * age * age, 0.0);
	float size = visible ? force * mix(0.7, 2.6, part) : 0.0;

	// A puff never goes through a static above it, such as a dock's deck: it shrinks below it.
	float ceiling = sea_at(middle.xz).r + room_at(middle.xz);
	size = clamp(ceiling - middle.y, 0.0, size);
	vec2 corner = UV * 2.0 - 1.0;
	VERTEX = middle + (INV_VIEW_MATRIX[0].xyz * corner.x - INV_VIEW_MATRIX[1].xyz * corner.y) * size;
	NORMAL = vec3(0.0, 1.0, 0.0);
	strength = (1.0 - part) * smoothstep(0.0, 0.1, part);
	look = INSTANCE_CUSTOM.zw * 7.0;
}

void fragment()
{
	float round_edge = 1.0 - smoothstep(0.0, 1.0, length(UV * 2.0 - 1.0));
	float drops = texture(noise, UV * 0.35 + look).r * 0.7 + texture(noise, UV - look).r * 0.3;
	ALBEDO = vec3(0.9);
	ROUGHNESS = 1.0;
	SPECULAR = 0.0;
	ALPHA = round_edge * strength * smoothstep(0.1, 0.7, drops);
}

// SPDX-License-Identifier: GPL-3.0-only
// Draws falling snow: flakes that drift down past the camera, swaying in a light wind.
//
// Every flake is a small flat piece in a box that goes along with the camera. It falls through it,
// and what leaves at the bottom comes back in at the top.
//
// INSTANCE_CUSTOM: its place in the box from 0 to 1, and a number from 0 to 1 of its own. Only the
// flakes whose number is below snowfall show, so more fall the harder it snows.
shader_type spatial;
render_mode cull_disabled, world_vertex_coords, depth_draw_never, shadows_disabled;

#include "res://working_colour.gdshaderinc"

uniform float snowfall : hint_range(0.0, 1.0) = 0.0;
uniform vec3 wind = vec3(1.2, 0.0, 0.5); // metres a second
uniform float fall_speed = 1.1; // metres a second

const vec3 box = vec3(36.0, 24.0, 36.0); // metres

varying float density;

void vertex()
{
	float own = INSTANCE_CUSTOM.w;
	float size = fract(own * 7.31);
	// Smaller flakes fall a little slower, and each sways in its own time.
	vec3 drift = (wind - vec3(0.0, fall_speed * mix(0.75, 1.2, size), 0.0)) * TIME;
	float phase = own * 63.0;
	drift.xz += vec2(sin(TIME * 0.9 + phase), cos(TIME * 0.7 + phase * 1.3)) * 0.35;
	vec3 camera = CAMERA_POSITION_WORLD;
	vec3 from_camera = mod(INSTANCE_CUSTOM.xyz * box + drift - camera, box) - box * 0.5;
	vec3 middle = camera + from_camera;

	vec2 corner = UV * 2.0 - 1.0;
	float half_size = mix(0.012, 0.03, size);
	VERTEX = middle + (INV_VIEW_MATRIX[0].xyz * corner.x - INV_VIEW_MATRIX[1].xyz * corner.y)
			* half_size;
	NORMAL = vec3(0.0, 1.0, 0.0);

	float away = length(from_camera / (box * 0.5));
	density = step(own, snowfall) * (1.0 - smoothstep(0.6, 1.0, away))
			* smoothstep(0.2, 0.6, length(from_camera));
}

void fragment()
{
	vec2 corner = UV * 2.0 - 1.0;
	ALBEDO = working(vec3(0.92, 0.94, 0.97));
	ROUGHNESS = 1.0;
	SPECULAR = 0.0;
	ALPHA = density * (1.0 - smoothstep(0.3, 1.0, length(corner)));
}

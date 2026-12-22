// SPDX-License-Identifier: GPL-3.0-only
// Draws the sand that a storm blows past the camera: billows of dust that hang together in fronts,
// and grains that streak by. Together with the fog, which hides what is far away, they make the
// storm.
//
// Every instance is a flat piece in a box that goes along with the camera. The wind carries it
// through, and what leaves on one side comes back in on the other.
//
// INSTANCE_CUSTOM: its place in the box from 0 to 1, and its kind and size: from 0 to 1 a billow, and
// from 1 to 2 a grain.
shader_type spatial;
render_mode cull_disabled, world_vertex_coords, depth_draw_never, shadows_disabled;

#include "res://working_colour.gdshaderinc"

uniform float storm : hint_range(0.0, 1.0) = 0.0;
uniform vec3 wind = vec3(17.0, 0.4, 6.0); // metres a second; the same way that the clouds drift
uniform vec3 billow_colour : source_color = vec3(0.74, 0.54, 0.36);
uniform vec3 grain_colour : source_color = vec3(0.86, 0.68, 0.48);
uniform sampler2D noise : filter_linear_mipmap, repeat_enable;
uniform sampler2D scene_depth : hint_depth_texture, filter_nearest, repeat_disable;

const vec3 billow_box = vec3(110.0, 36.0, 110.0); // metres
const vec3 grain_box = vec3(26.0, 14.0, 26.0);

varying float density;
varying vec2 look; // so that no two billows look the same
varying flat float is_grain;

void vertex()
{
	is_grain = step(1.0, INSTANCE_CUSTOM.w);
	float size = fract(INSTANCE_CUSTOM.w);
	vec3 box = mix(billow_box, grain_box, is_grain);
	// No two are equally fast.
	vec3 blown = wind * mix(mix(0.8, 1.1, size), mix(1.1, 1.6, size), is_grain) * TIME;
	vec3 camera = CAMERA_POSITION_WORLD;
	vec3 from_camera = mod(INSTANCE_CUSTOM.xyz * box + blown - camera, box) - box * 0.5;
	vec3 middle = camera + from_camera;
	if (is_grain > 0.5)
		middle.y += sin(TIME * mix(3.0, 7.0, size) + size * 40.0) * 0.25; // it hops

	vec2 corner = UV * 2.0 - 1.0;
	vec3 right = INV_VIEW_MATRIX[0].xyz;
	vec3 up = INV_VIEW_MATRIX[1].xyz;
	vec2 half_size = vec2(mix(11.0, 19.0, size), mix(6.0, 10.0, size));
	if (is_grain > 0.5) {
		// A streak along the wind.
		right = normalize(wind);
		up = normalize(cross(right, middle - camera));
		half_size = vec2(mix(0.12, 0.45, size), 0.008);
	}
	VERTEX = middle + right * corner.x * half_size.x - up * corner.y * half_size.y;
	NORMAL = vec3(0.0, 1.0, 0.0);

	// Fronts of thicker dust go by, with clearer air between them.
	float front = textureLod(noise, (middle.xz - wind.xz * TIME) / 420.0, 0.0).r;
	float away = length(from_camera / (box * 0.5));
	density = storm * (1.0 - smoothstep(0.65, 1.0, away));
	density *= mix(smoothstep(0.3, 0.7, front), 1.0, is_grain);
	density *= smoothstep(mix(5.0, 0.6, is_grain), mix(16.0, 1.5, is_grain), length(from_camera));
	look = INSTANCE_CUSTOM.xz * 7.0;
}

void fragment()
{
	vec2 corner = UV * 2.0 - 1.0;
	ROUGHNESS = 1.0;
	SPECULAR = 0.0;
	if (is_grain > 0.5) {
		ALBEDO = working(grain_colour);
		ALPHA = density * 0.55 * (1.0 - abs(corner.x)) * (1.0 - corner.y * corner.y);
	} else {
		ALBEDO = working(billow_colour);
		float body = 1.0 - smoothstep(0.2, 1.0, length(corner));
		float lumps = texture(noise, UV * vec2(0.22, 0.4) + look - vec2(TIME * 0.02, 0.0)).r * 0.6
				+ texture(noise, UV * vec2(0.6, 1.1) - look - vec2(TIME * 0.05, 0.0)).r * 0.4;
		// Its flat shape never cuts a hard line through what is behind it.
		vec4 behind = INV_PROJECTION_MATRIX
				* vec4(SCREEN_UV * 2.0 - 1.0, texture(scene_depth, SCREEN_UV).r, 1.0);
		float gap = length(behind.xyz / behind.w) - length(VERTEX);
		ALPHA = density * body * smoothstep(0.35, 0.65, lumps) * 0.7 * smoothstep(0.0, 6.0, gap);
	}
}

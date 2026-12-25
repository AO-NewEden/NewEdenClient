// SPDX-License-Identifier: GPL-3.0-only
// Draws what a waterfall throws up where it lands in a pool: low mist that rolls out over the water,
// and drops. They never stop. Every instance stands at the fall's foot, and its x axis is the way
// the fall runs.
//
// INSTANCE_CUSTOM: 0 for mist and 1 for a drop; a random number; the fall's force, which is 1 for
// one of 25 metres; and the pool's level.
shader_type spatial;
render_mode cull_disabled, world_vertex_coords, depth_draw_never, shadows_disabled;

#include "res://working_colour.gdshaderinc"

uniform sampler2D mist_noise : filter_linear_mipmap, repeat_enable;
uniform sampler2D scene_depth : hint_depth_texture, filter_nearest, repeat_disable;
uniform float farthest = 500.0; // metres
uniform vec3 white_tint = vec3(1.0); // as liquid.gdshader's: the mist carries less than the water

varying flat int kind;
varying float shown; // how much of it is left, from 1 to 0
varying vec2 look; // so that no two are the same
varying float above; // metres above the pool

void vertex()
{
	vec3 foot = MODEL_MATRIX[3].xyz;
	vec3 way = MODEL_MATRIX[0].xyz;
	vec3 side = MODEL_MATRIX[2].xyz;
	kind = int(INSTANCE_CUSTOM.x + 0.5);
	float one = INSTANCE_CUSTOM.y;
	float two = fract(one * 91.7 + 0.37);
	float three = fract(one * 47.3 + 0.71);
	float force = INSTANCE_CUSTOM.z;
	vec2 corner = UV * 2.0 - 1.0;
	look = vec2(one, two) * 7.0;

	vec3 right = INV_VIEW_MATRIX[0].xyz;
	vec3 up = INV_VIEW_MATRIX[1].xyz;
	vec3 middle = foot;
	vec2 size;

	if (kind == 0) {
		float life = mix(3.5, 7.5, two);
		float age = fract(TIME / life + one);
		float since = age * life;
		float large = mix(0.3, 3.2, sqrt(min(force, 1.0)));
		middle += way * since * mix(0.3, 1.5, three) * min(0.5 + force, force * 4.0)
				+ side * since * (two - 0.5) * 0.8
				+ vec3(0.0, large * 0.25 + since * mix(0.05, 0.55, fract(one * 13.7)) * force, 0.0);
		size = vec2(1.35, 0.8) * large * mix(0.7, 1.9, sqrt(age)) * mix(0.7, 1.2, three);
		shown = smoothstep(0.0, 0.2, age) * (1.0 - smoothstep(0.35, 1.0, age));
	} else {
		vec3 speed = way * mix(-0.4, 2.6, two) + side * (fract(one * 29.3) - 0.5) * 2.6
				+ vec3(0.0, mix(1.5, 5.5, three * three) * sqrt(force), 0.0);
		float life = 2.0 * speed.y / 9.81;
		float since = fract(TIME / life + one * 17.0) * life;
		middle += speed * since - vec3(0.0, 4.905 * since * since, 0.0);
		vec3 now = speed - vec3(0.0, 9.81 * since, 0.0);
		vec3 seen = now - INV_VIEW_MATRIX[2].xyz * dot(now, INV_VIEW_MATRIX[2].xyz);
		up = length(seen) > 0.2 ? normalize(seen) : up;
		right = normalize(cross(up, INV_VIEW_MATRIX[2].xyz));
		float width = mix(0.012, 0.05, pow(fract(one * 37.9), 3.0));
		size = vec2(width, width * (1.0 + length(seen) * 0.35));
		shown = 0.8;
	}
	if (distance(foot, CAMERA_POSITION_WORLD) > farthest)
		size = vec2(0.0);
	VERTEX = middle + right * corner.x * size.x - up * corner.y * size.y;
	above = VERTEX.y - INSTANCE_CUSTOM.w;
	NORMAL = vec3(0.0, 1.0, 0.0); // lit like the water around it
}

void fragment()
{
	vec2 corner = UV * 2.0 - 1.0;
	ALBEDO = working(vec3(0.86, 0.9, 0.92) * mix(vec3(1.0), white_tint, 0.5));
	ROUGHNESS = 1.0;
	SPECULAR = 0.0;
	if (kind == 1) {
		ALPHA = smoothstep(1.0, 0.5, length(corner)) * shown;
	} else {
		float lumps = texture(mist_noise, UV * 0.22 + look - vec2(TIME * 0.01)).r * 0.6
				+ texture(mist_noise, UV * 0.6 - look).r * 0.4;
		float body = 1.0 - smoothstep(0.0, 1.0, length(corner));
		vec4 behind = INV_PROJECTION_MATRIX
				* vec4(SCREEN_UV * 2.0 - 1.0, texture(scene_depth, SCREEN_UV).r, 1.0);
		float gap = length(behind.xyz / behind.w) - length(VERTEX);
		ALPHA = body * smoothstep(0.2, 0.75, lumps) * shown * 0.3 * smoothstep(0.0, 1.5, gap)
				* smoothstep(0.5, 4.0, length(VERTEX))
				* smoothstep(0.05, 1.2, above); // the water would cut it off in a line
	}
}

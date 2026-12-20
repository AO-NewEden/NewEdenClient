// SPDX-License-Identifier: GPL-3.0-only
// Draws lakes, rivers and other liquids. COLOR is the liquid's colour, and its alpha how hard it is
// to see through. UV.x is how much it glows. UV.y is 1 for water that can be part of the open sea.
shader_type spatial;
render_mode cull_disabled;

#include "res://water.gdshaderinc"
#include "res://sea_map.gdshaderinc"

uniform bool has_sea = false;

varying vec3 world;
varying vec3 surface;
varying vec3 tint;

void vertex()
{
	world = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	surface = normalize(MODEL_NORMAL_MATRIX * NORMAL);
	tint = pow(COLOR.rgb, vec3(2.2));
}

void fragment()
{
	if (has_sea && UV.y > 0.5 && is_sea(world.xz))
		discard; // sea.gdshader draws it

	float eye_distance = length(VERTEX);
	vec2 tilt = ripple_tilt(world.xz, eye_distance);
	NORMAL = facing_normal(normalize(surface + vec3(tilt.x, 0.0, tilt.y)), VIEW, VIEW_MATRIX);

	float thickness = max(thickness_at(SCREEN_UV, INV_PROJECTION_MATRIX, eye_distance), 0.0);
	vec3 clear;
	vec3 behind = see_through(COLOR, SCREEN_UV, tilt, INV_PROJECTION_MATRIX, eye_distance,
			thickness, clear);

	float glow = UV.x * (0.6 + tilt.x + tilt.y);
	ALBEDO = tint * (1.0 - clear);
	EMISSION = behind + tint * max(glow, 0.0);
	ROUGHNESS = mix(0.08, 0.9, UV.x);
	SPECULAR = 0.25;
	ALPHA = smoothstep(0.0, 0.15, thickness); // no hard line along the shore
}

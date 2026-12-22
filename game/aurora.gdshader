// SPDX-License-Identifier: GPL-3.0-only
// Draws the aurora over the sky, on a flat piece that fills the screen behind everything else. It's
// not a part of the sky's own shader, as Godot would then render the sky's light anew in every frame.
// That one only has it in what water mirrors.
shader_type spatial;
render_mode unshaded, blend_add, depth_draw_never, cull_disabled, shadows_disabled, fog_disabled;

#include "res://aurora.gdshaderinc"
#include "res://working_colour.gdshaderinc"

void vertex()
{
	POSITION = vec4(VERTEX.xy, 0.0, 1.0); // as far away as anything can be
}

void fragment()
{
	vec4 ahead = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, 0.5, 1.0);
	vec3 eye = normalize((INV_VIEW_MATRIX * vec4(ahead.xyz / ahead.w, 0.0)).xyz);
	ALBEDO = working(aurora_light(eye, 28));
}

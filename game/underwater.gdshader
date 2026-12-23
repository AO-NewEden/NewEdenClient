// SPDX-License-Identifier: GPL-3.0-only
// What the camera sees from inside a body of water (UnderwaterView, src/client/underwater_view.h):
// drawn over all of the screen, after everything else. Between the water's level and the ground
// all is water, so each pixel is seen through as much of it as its view ray runs through: as far
// as what's there, or as far as the surface when it looks up and out of it. The water takes the
// light as the lakes' own depth colour does: a third is left after `clear` metres.
shader_type spatial;
render_mode unshaded, depth_test_disabled, depth_draw_never, cull_disabled, shadows_disabled,
		fog_disabled;

#include "res://working_colour.gdshaderinc"

uniform sampler2D depth : hint_depth_texture, filter_nearest, repeat_disable;
global uniform float daylight; // 1 by day, and near 0 at night
uniform float level = 0.0; // of the water the camera is in, in the world
uniform vec3 colour : source_color = vec3(0.05, 0.06, 0.05); // the water's own
uniform float clear = 1.0; // metres of it that let about a third of the light through

void vertex()
{
	// A quad from -1 to 1: all of the screen, in front of everything.
	POSITION = vec4(VERTEX.xy, 1.0, 1.0);
}

void fragment()
{
	float far = texture(depth, SCREEN_UV).r;
	vec4 there = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, far, 1.0);
	vec3 seen = there.xyz / there.w;
	float through_water = length(seen);
	vec3 way = normalize((INV_VIEW_MATRIX * vec4(normalize(seen), 0.0)).xyz);
	vec3 eye = INV_VIEW_MATRIX[3].xyz;
	// Looking up, the water ends at its surface.
	if (way.y > 1e-4)
		through_water = min(through_water, (level - eye.y) / way.y);
	ALBEDO = working(colour * daylight);
	ALPHA = 1.0 - exp(-max(through_water, 0.0) / max(clear, 0.01));
}

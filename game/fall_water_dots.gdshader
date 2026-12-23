// SPDX-License-Identifier: GPL-3.0-only
// The particles of simulated falling water as dots, see src/client/fall_water.h. Each point of the
// mesh is moved to where its particle is.
shader_type spatial;
render_mode unshaded, cull_disabled, shadows_disabled;

#include "res://working_colour.gdshaderinc"

uniform sampler2D positions : filter_nearest, repeat_disable;
uniform int side = 1; // of the texture, in particles

void vertex()
{
	vec4 place = texelFetch(positions, ivec2(VERTEX_ID % side, VERTEX_ID / side), 0);
	VERTEX = (inverse(MODEL_MATRIX) * vec4(place.xyz, 1.0)).xyz;
	POINT_SIZE = 3.0;
}

void fragment()
{
	ALBEDO = working(vec3(0.75, 0.86, 0.95));
}

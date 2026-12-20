// SPDX-License-Identifier: GPL-3.0-only
// Reads the map of the open sea, which the client makes from the ground (src/data/sea_map.h).

// One texel for each corner of the ground's cells: the calm sea's level, the distance to the shore
// (below zero on land), how hard waves hit the shore (its steepness, less the force they lose on a
// shallow approach), and the depth (below zero above the sea).
uniform sampler2D sea_map : filter_linear, repeat_disable;
uniform float cell_size = 4.0;

// How far the water may rise above the calm sea before it meets the underside of a static.
uniform sampler2D room_map : filter_linear, repeat_disable;
uniform float room_cell = 1.0;

float room_at(vec2 place)
{
	vec2 texel = vec2(place.x, -place.y) / room_cell;
	return textureLod(room_map, (texel + 0.5) / vec2(textureSize(room_map, 0)), 0.0).r;
}

// How far inland the sea is drawn, so that waves can wash up the beach. Other water leaves this
// part to the sea.
const float SEA_EDGE = 24.0;

vec2 cell_at(vec2 place)
{
	return vec2(place.x, -place.y) / cell_size;
}

vec4 sea_at(vec2 place)
{
	return textureLod(sea_map, (cell_at(place) + 0.5) / vec2(textureSize(sea_map, 0)), 0.0);
}

bool is_sea(vec2 place)
{
	vec2 cell = cell_at(place);
	vec2 last = vec2(textureSize(sea_map, 0) - 1);
	return all(greaterThanEqual(cell, vec2(0.0))) && all(lessThanEqual(cell, last))
			&& sea_at(place).g > -SEA_EDGE;
}

// The way out to sea from the shore, a direction of length 1, measured over step metres. None where
// the distance to the shore jumps, next to water that isn't the sea.
vec2 seaward_at(vec2 place, float step)
{
	float here = sea_at(place).g;
	vec2 slope = vec2(sea_at(place + vec2(step, 0.0)).g - here,
			sea_at(place + vec2(0.0, step)).g - here) / step;
	float steepness = length(slope);
	return steepness > 0.01 && steepness < 2.0 ? slope / steepness : vec2(0.0);
}

// The ground's height, on the same triangles that the ground is drawn with.
float ground_at(vec2 place)
{
	ivec2 last = textureSize(sea_map, 0) - 1;
	vec2 cell = clamp(cell_at(place), vec2(0.0), vec2(last) - 0.001);
	ivec2 corner = ivec2(cell);
	vec2 part = cell - vec2(corner);
	vec4 east = texelFetch(sea_map, corner + ivec2(1, 0), 0);
	vec4 north = texelFetch(sea_map, corner + ivec2(0, 1), 0);
	float east_height = east.r - east.a;
	float north_height = north.r - north.a;
	if (part.x + part.y < 1.0) {
		vec4 near = texelFetch(sea_map, corner, 0);
		float height = near.r - near.a;
		return height + (east_height - height) * part.x + (north_height - height) * part.y;
	}
	vec4 far = texelFetch(sea_map, corner + ivec2(1, 1), 0);
	float height = far.r - far.a;
	return height + (north_height - height) * (1.0 - part.x)
			+ (east_height - height) * (1.0 - part.y);
}

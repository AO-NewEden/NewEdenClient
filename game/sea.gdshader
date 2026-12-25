// SPDX-License-Identifier: GPL-3.0-only
// Draws the open sea: swell, surf that breaks on the shore, foam, and the sand it leaves wet.
shader_type spatial;
render_mode cull_disabled, world_vertex_coords, depth_draw_always, shadows_disabled;

#include "res://water.gdshaderinc"
#include "res://surf.gdshaderinc"
#include "res://working_colour.gdshaderinc"

uniform sampler2D foam_pattern : filter_linear_mipmap_anisotropic, repeat_enable;
// The original's deep blue out at sea, turning teal as the water gets shallower (Joe). Not linear,
// like COLOR in liquid.gdshader.
uniform vec4 water_colour = vec4(0.0, 0.094, 0.416, 0.8);
uniform vec4 shallow_colour = vec4(0.02, 0.33, 0.36, 0.8);
uniform float shallow_depth = 2.0; // metres; teal up to here
uniform float deep_depth = 18.0; // metres; deep blue from here

varying vec2 place; // where this bit of water would be without waves
varying vec3 surface;
varying float bare; // how far the ground stands out of the water, in metres

void vertex()
{
	place = VERTEX.xz;
	float eye_distance = distance(VERTEX, CAMERA_POSITION_WORLD);
	vec4 sea = sea_at(place);
	vec4 sea_x = sea_at(place + vec2(0.75, 0.0));
	vec4 sea_z = sea_at(place + vec2(0.0, 0.75));

	float unused;
	float height = sea_height(place, sea, eye_distance, unused);
	float height_x = sea_height(place + vec2(0.75, 0.0), sea_x, eye_distance, unused);
	float height_z = sea_height(place + vec2(0.0, 0.75), sea_z, eye_distance, unused);
	surface = normalize(vec3(height - height_x, 0.75, height - height_z));
	NORMAL = surface;
	VERTEX.y = sea.r + height;

	// Where a wave has run back, a thin film stays on the sand.
	float film = ground_at(place) + 0.03 + eye_distance * 0.0005;
	bare = film - VERTEX.y;
	if (sea.g < 4.0 && sea.a > -run_up * 1.3)
		VERTEX.y = max(VERTEX.y, film);

	// Waves never rise through a static above them, such as a dock's deck.
	VERTEX.y = min(VERTEX.y, sea.r + room_at(place) - 0.05);
}

void fragment()
{
	if (!is_sea(place))
		discard;

	vec4 sea = sea_at(place);
	float wall = shore_wall(sea);
	float eye_distance = length(VERTEX);
	vec2 tilt = ripple_tilt(place, eye_distance);
	bool from_below = dot(VIEW_MATRIX[1].xyz, VIEW) < 0.0;
	NORMAL = facing_normal(normalize(surface + vec3(tilt.x, 0.0, tilt.y)), from_below, VIEW,
			VIEW_MATRIX, 0.08);

	vec4 colour = mix(shallow_colour, water_colour, smoothstep(shallow_depth, deep_depth, sea.a));
	float thickness = max(thickness_at(SCREEN_UV, INV_PROJECTION_MATRIX, eye_distance), 0.0);
	vec3 clear;
	vec3 behind = see_through(colour, SCREEN_UV, tilt, INV_PROJECTION_MATRIX, eye_distance,
			thickness, clear);
	// Mixed as sRGB with the sea's own colours, which are written that way; all of it goes into the
	// working space at the end.
	behind = from_working(behind);

	// Foam: tumbling on breaking waves and trailing behind them, where waves hit a wall, and along
	// the edge of the water as it runs up and back.
	float breaking;
	float crest;
	surf(place, sea, breaking, crest);
	float since = fract(wave_phase(place, sea.g));
	float since_shore = fract(wave_phase(place, 0.0));
	float last_size = wave_size(floor(wave_phase(place, 0.0)), place);
	float foam = breaking * max(crest, 0.85 * exp(-3.2 * since));
	foam = max(foam, wall * (1.0 - smoothstep(0.0, 8.0, sea.g)) * last_size
			* (0.25 + exp(-2.5 * since_shore)));
	float below = thickness * abs(dot(VIEW, (VIEW_MATRIX * vec4(0.0, 1.0, 0.0, 0.0)).xyz));
	foam = max(foam, (1.0 - smoothstep(0.02, 0.3, below)) * (0.3 + 0.6 * exp(-2.0 * since_shore))
			* step(-SEA_EDGE, sea.g) * step(sea.g, 12.0));
	foam = clamp(foam, 0.0, 1.0);

	vec2 drift = TIME * vec2(0.02, 0.013);
	float pattern = texture(foam_pattern, place / 7.0 + drift + tilt * 0.1).r * 0.6
			+ texture(foam_pattern, place.yx / 2.3 - drift).r * 0.4;
	float white = smoothstep(0.9 - foam, 1.4 - foam, pattern + 0.15 * foam);

	vec3 tint = pow(colour.rgb, vec3(2.2));
	ALBEDO = mix(tint * (1.0 - clear), vec3(0.85), white);
	EMISSION = behind * (1.0 - white);
	ROUGHNESS = mix(0.08, 0.9, white);
	SPECULAR = 0.25;
	ALPHA = max(smoothstep(0.0, 0.15, thickness), white * smoothstep(0.0, 0.03, thickness));

	// Wet sand, with the last of the foam on it.
	float film = smoothstep(0.0, 0.02, bare);
	if (film > 0.0) {
		float wet = 1.0 - smoothstep(run_up * 0.4, run_up * 0.95, -sea.a);
		float left = smoothstep(0.75, 1.0, pattern + 0.5 * exp(-2.5 * since_shore) * last_size) * wet;
		ALBEDO = mix(ALBEDO, mix(vec3(0.02, 0.018, 0.015), vec3(0.8), left), film);
		EMISSION *= 1.0 - film;
		ROUGHNESS = mix(ROUGHNESS, 0.25 + 0.6 * left, film);
		ALPHA = mix(ALPHA, max(wet * 0.45, left * 0.8), film);
	}
	ALBEDO = working(ALBEDO);
	EMISSION = working(EMISSION);
}

// SPDX-License-Identifier: GPL-3.0-only
// The waves of the open sea. The water and the spray both use this, so they always agree.
//
// Near land, waves run towards the shore. Their phase counts waves: it is a whole number on a crest
// and grows by one every period. Just after a crest has passed, the phase's fraction is small.
#include "res://sea_map.gdshaderinc"

uniform sampler2D noise : filter_linear_mipmap, repeat_enable;
uniform float wave_height : hint_range(0.0, 4.0) = 1.5; // metres, for the largest surf
uniform float wave_period : hint_range(2.0, 20.0) = 7.0; // seconds
uniform float surf_width : hint_range(20.0, 200.0) = 75.0; // metres, from the shore outwards
// Metres, how high waves wash up a beach. Against a wall they rise 1.8 times as high, which must stay
// below SeaMap::MostRunUp (src/data/sea_map.h).
uniform float run_up : hint_range(0.0, 0.55) = 0.5;
uniform float swell_height : hint_range(0.0, 2.0) = 0.45; // metres, far from the shore

float wave_phase(vec2 place, float to_shore)
{
	// Waves slow down and bunch up as the water gets shallow. The noise bends their long lines.
	return TIME / wave_period + 0.55 * sqrt(max(to_shore, 0.0) + 1.0)
			+ textureLod(noise, place / 260.0, 0.0).r * 2.0;
}

// How large one wave is at a place, up to 1. Waves differ, and none is the same all along the shore.
float wave_size(float number, vec2 place)
{
	float size = fract(sin(number * 12.9898) * 43758.5453);
	float along = textureLod(noise, place / 110.0 + vec2(number * 0.37, number * 0.61), 0.0).r;
	return (0.5 + 0.5 * size) * smoothstep(0.2, 0.6, along);
}

// From 0 on a beach, or where waves reach the shore spent, to 1 on rocks and walls in deep water.
float shore_wall(vec4 sea)
{
	return smoothstep(0.45, 1.1, sea.b);
}

// How far the last wave has washed up the shore: it rushes up, then slowly runs back.
float wash(vec2 place, float phase)
{
	float since = fract(phase);
	return wave_size(floor(phase), place) * smoothstep(0.0, 0.18, since)
			* (1.0 - smoothstep(0.22, 1.0, since));
}

// The surf's height above the calm sea. In breaking, how much of the wave is tumbling foam; in
// crest, how near the top of a wave this is.
float surf(vec2 place, vec4 sea, out float breaking, out float crest)
{
	float deep = max(sea.a, 0.0);
	float phase = wave_phase(place, sea.g);
	float since = fract(phase);
	float size = wave_height * wave_size(floor(phase + 0.5), place)
			* (1.0 - smoothstep(surf_width * 0.35, surf_width, sea.g));

	// The front grows steeper in shallow water. The back always stays gentle.
	float front = mix(0.2, 0.45, smoothstep(0.4, 4.5, deep));
	crest = max(exp(-14.0 * since * since), smoothstep(1.0 - front, 1.0, since));

	// A wave breaks where the water isn't deep enough to carry it, and shrinks from there on.
	breaking = smoothstep(0.25, 0.6, size / max(deep, 0.15)) * smoothstep(0.05, 0.3, size)
			* step(0.0, sea.g);
	return min(size, deep * 0.75) * (crest - 0.2);
}

float swell_wave(vec2 place, vec2 direction, float wavelength, float offset, float eye_distance)
{
	float turn = dot(place, direction) * TAU / wavelength
			- TIME * sqrt(9.81 * TAU / wavelength) + offset;
	float sharp = pow(sin(turn) * 0.5 + 0.5, 1.6) * 2.0 - 0.8;
	return sharp * (1.0 - smoothstep(wavelength * 9.0, wavelength * 22.0, eye_distance));
}

// The waves of the open water, which give way to the surf near land.
float swell(vec2 place, vec4 sea, float eye_distance)
{
	float sum = swell_wave(place, vec2(0.8, 0.6), 41.0, 0.0, eye_distance)
			+ swell_wave(place, vec2(0.96, -0.28), 27.0, 1.3, eye_distance) * 0.7
			+ swell_wave(place, vec2(0.28, 0.96), 17.0, 4.1, eye_distance) * 0.4
			+ swell_wave(place, vec2(-0.6, 0.8), 11.0, 2.2, eye_distance) * 0.25;
	return sum * swell_height * 0.5 * smoothstep(surf_width * 0.2, surf_width, sea.g)
			* clamp(sea.a / 4.0, 0.0, 1.0);
}

// The height of the whole moving sea above the calm one.
float sea_height(vec2 place, vec4 sea, float eye_distance, out float crest)
{
	float breaking;
	float height = surf(place, sea, breaking, crest)
			* (1.0 - smoothstep(200.0, 500.0, eye_distance));
	crest *= breaking;

	// Near the shore the whole surface rises with each wave. Against a wall it rises further.
	float wall = shore_wall(sea);
	height += wash(place, wave_phase(place, 0.0)) * run_up * mix(1.0, 1.8, wall)
			* (1.0 - smoothstep(0.0, mix(9.0, 5.0, wall), sea.g));
	return height + swell(place, sea, eye_distance);
}

// SPDX-License-Identifier: GPL-3.0-only
// What all lava looks like: a bright orange melt with dark crumbs and lumps of crust floating on it.
// Where it is hottest there are yellow veins, and stretches of yellow.

#include "res://working_colour.gdshaderinc"

uniform sampler2D lava_noise : filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec3 crust_dark : source_color = vec3(0.05, 0.045, 0.045);
uniform vec3 crust_light : source_color = vec3(0.17, 0.15, 0.15);
uniform vec2 drift = vec2(0.16, 0.11); // metres a second, of what floats where nothing drives it
uniform float turn_length = 7.0; // seconds until the crust has melted and formed again
uniform float brightness = 1.0;

float noise(vec2 place)
{
	return texture(lava_noise, place).r;
}

vec3 random(vec2 cell)
{
	vec3 mixed = vec3(dot(cell, vec2(127.1, 311.7)), dot(cell, vec2(269.5, 183.3)),
			dot(cell, vec2(419.2, 371.9)));
	return fract(sin(mixed) * 43758.5453);
}

// Ragged lumps scattered over a grid of cells of length 1. A share of the cells has one, up to
// radius large. Returns how far inside the nearest one this is, in cells, and below zero outside.
float lumps(vec2 place, float share, float radius, float ragged)
{
	vec2 cell = floor(place);
	float inside = -1.0;
	for (int y = -1; y <= 1; y++) {
		for (int x = -1; x <= 1; x++) {
			vec2 other = cell + vec2(float(x), float(y));
			vec3 pick = random(other);
			if (pick.z > share)
				continue;
			// Rarer ones are the first to go, and shrink before they do.
			float size = radius * mix(0.45, 1.0, fract(pick.z * 91.7))
					* smoothstep(0.0, 0.12, share - pick.z);
			vec2 away = place - other - mix(vec2(0.2), vec2(0.8), pick.xy);
			away.x *= mix(0.7, 1.3, fract(pick.x * 57.3));
			inside = max(inside, size - length(away));
		}
	}
	return inside + ragged * radius;
}

// 1 inside a shape and 0 outside, with an edge no sharper than a pixel.
float shape(float inside, vec2 place)
{
	float pixel = max(length(dFdx(place)), length(dFdy(place)));
	return smoothstep(-0.5, 0.5, inside / max(pixel, 0.03));
}

// The melt's light, from dark red over orange to yellow.
vec3 glow_of(float heat)
{
	vec3 colour = mix(vec3(0.42, 0.012, 0.002), vec3(1.0, 0.065, 0.004), smoothstep(0.0, 0.45, heat));
	colour = mix(colour, vec3(1.1, 0.25, 0.01), smoothstep(0.45, 0.72, heat));
	return mix(colour, vec3(1.25, 0.86, 0.03), smoothstep(0.74, 0.95, heat));
}

struct Melt
{
	vec3 crust; // its colour, times how much of it there is
	vec3 light;
	float covered; // by crust
};

Melt mix_melts(Melt first, Melt second, float share)
{
	return Melt(mix(first.crust, second.crust, share), mix(first.light, second.light, share),
			mix(first.covered, second.covered, share));
}

// The surface of the lava, where floating is a place that moves along with it, in metres. Bank is 1
// at the bank, hot is 1 close to a source, and vent is how many metres inside a hot spot this is.
Melt melt_at(vec2 floating, float bank, float folds, float hot, float vent)
{
	float rough = noise(floating / 13.0) - 0.5;
	float fine = noise(floating.yx / 4.3) - 0.5;
	float finest = noise(floating / 1.7 + 0.5) - 0.5;
	vec2 bent = floating + vec2(rough, fine) * 0.9;

	// The melt.
	float heat = 0.36 + rough * 0.45 + fine * 0.75 + finest * 0.65 + folds * 0.16 + hot * 0.12;
	float ridge = 1.0 - abs(noise(bent / 19.0) * 2.0 - 1.0);
	float small_ridge = 1.0 - abs(noise(bent.yx / 8.0 + 0.3) * 2.0 - 1.0);
	float veins = smoothstep(0.82, 0.98, max(ridge, small_ridge * 0.97) + (hot - 0.5) * 0.22);
	heat = max(heat, mix(0.55, 0.92, hot) * veins);

	// Pools of yellow, and wide stretches of it at the hottest places.
	float pool = max(smoothstep(-0.1, 0.1, vent),
			smoothstep(0.95, 1.1, hot + rough * 0.5 + fine * 0.6));
	heat = mix(heat, 0.95 + fine * 0.35 + finest * 0.3, pool);

	// Crust: crumbs of two sizes, and lumps with a hot ring around them.
	float crowd = clamp(0.72 + bank * 0.3 + folds * 0.25 + rough * 0.8 - hot * 0.45, 0.0, 1.0);
	vec2 crumb_place = bent / 0.85;
	vec2 piece_place = bent / 2.1 + 17.0;
	vec2 lump_place = (floating + vec2(rough, fine) * 1.1) / 11.0;
	float crumb_inside = lumps(crumb_place, crowd * 1.05, 0.42, finest * 0.9);
	float crumbs = shape(crumb_inside, crumb_place);
	// Crumbs too small to see blend into the melt.
	float pixel = max(length(dFdx(crumb_place)), length(dFdy(crumb_place)));
	crumbs = mix(crumbs, crowd * 0.35, smoothstep(0.35, 0.9, pixel));
	float piece_inside = lumps(piece_place, crowd * 0.8, 0.36, fine * 0.7);
	float pieces = shape(piece_inside, piece_place);
	// The melt is cooler around them.
	heat -= (1.0 - veins) * (1.0 - pool) * 0.22
			* max(smoothstep(-0.3, 0.0, crumb_inside), smoothstep(-0.25, 0.0, piece_inside));
	float lump_inside = lumps(lump_place, 0.3, 0.13, fine * 0.35);
	float lump = shape(lump_inside, lump_place);
	heat = max(heat, smoothstep(-0.05, -0.005, lump_inside) * 0.86);
	float crust = max(max(crumbs, pieces) * (1.0 - pool), lump);

	float grain = clamp(0.5 + finest * 1.3 + fine * 1.4, 0.0, 1.0);
	return Melt(working(mix(crust_dark, crust_light, grain) * crust),
			working(glow_of(clamp(heat, 0.0, 1.0)) * brightness * (1.0 - crust)
					+ vec3(0.05, 0.003, 0.0) * crust * (1.0 - grain)),
			crust);
}

// How hot a level stretch of lava is at a place, away from its bank.
float pool_heat(vec2 still)
{
	return smoothstep(0.45, 0.85, noise(still / 230.0 + TIME * 0.0005) * 0.65
			+ noise(still / 70.0 + 0.6) * 0.35);
}

// Currents would draw the crust out ever further. So two sets of it take turns: each melts away and
// starts anew while only the other shows. They change places bit by bit, in small patches, so that
// it never changes all at once. Both have to be at the same moment of their turn everywhere, or that
// would stretch them too. Returns how much of the second set shows.
float second_share(vec2 still)
{
	float bit = 0.12 + 0.76 * smoothstep(0.2, 0.8, noise(still / 9.0 + 0.2));
	return smoothstep(-0.05, 0.05, abs(fract(TIME / turn_length) * 2.0 - 1.0) - bit);
}

// Where a place of the first or the second set came from, at this speed.
vec2 carried(vec2 still, vec2 speed, bool second)
{
	float turns = TIME / turn_length + (second ? 0.5 : 0.0);
	return still - speed * (fract(turns) - 0.5) * turn_length + mod(floor(turns), 9.0) * 31.0
			+ (second ? 13.0 : 0.0);
}

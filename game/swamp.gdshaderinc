// SPDX-License-Identifier: GPL-3.0-only
// What floats on a swamp: a carpet of duckweed, thickest along the banks and torn open farther out,
// groups of lily pads, and bubbles of gas that burst and send out a ring. It needs
// ground_depth.gdshaderinc.

uniform sampler2D weed_noise : filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec3 weed_dark : source_color = vec3(0.14, 0.18, 0.07);
uniform vec3 weed_light : source_color = vec3(0.32, 0.36, 0.14);
uniform vec2 weed_cover = vec2(0.78, 0.1); // the share it covers by the bank, and where it's deep
uniform vec3 pad_dark : source_color = vec3(0.11, 0.20, 0.09);
uniform vec3 pad_light : source_color = vec3(0.27, 0.36, 0.15);
uniform vec3 pad_old : source_color = vec3(0.36, 0.27, 0.12);

// Four numbers from 0 to 1 for a cell of a grid. Whole numbers stay exact far from the origin.
vec4 cell_chances(ivec2 cell)
{
	uvec2 mixed = uvec2(cell) * uvec2(1597334673u, 3812015801u);
	uint seed = (mixed.x ^ mixed.y) * 1597334673u;
	uvec4 many = uvec4(seed, seed * 48271u, seed * 69621u, seed * 16807u);
	many ^= many >> uvec4(15u);
	many *= uvec4(2246822519u);
	many ^= many >> uvec4(13u);
	return vec4(many & uvec4(0xffffu)) / 65535.0;
}

// The duckweed at a place, and in its alpha how much of it covers the water. Pixel is how many
// metres of the water one covers. Up close the carpet is made of single leaves, and frays into them.
vec4 duckweed_at(vec2 place, float below, float pixel)
{
	vec2 torn = vec2(texture(weed_noise, place / 61.0).r, texture(weed_noise, place.yx / 67.0).r);
	vec2 bent = place + (torn - 0.5) * 9.0;
	float height = texture(weed_noise, bent / 430.0).r * 0.32 + texture(weed_noise, bent / 105.0).r * 0.3
			+ texture(weed_noise, bent.yx / 29.0).r * 0.24 + texture(weed_noise, place / 6.3).r * 0.14;
	float cover = mix(weed_cover.x, weed_cover.y, smoothstep(0.05, 0.75, below));
	float above = height - (0.72 - cover * 0.44); // the noise mostly lies between these
	float dense = smoothstep(-0.03, 0.035, above);

	// Old leaves turn yellow in patches, and thick mats are brighter.
	float fine = texture(weed_noise, place / 1.7).r;
	float old = texture(weed_noise, place.yx / 37.0 + 0.4).r;
	float grain = texture(weed_noise, place.yx / 0.53).r - 0.5;
	float bright = clamp(0.3 + above * 2.2 + (fine - 0.5) * 0.7 + (old - 0.5) * 0.8 + grain * 1.3,
			0.0, 1.0);

	float close = 1.0 - smoothstep(0.004, 0.014, pixel);
	float alpha = smoothstep(0.25, 0.75, dense + (fine - 0.5) * 0.7 + grain * 0.7);
	if (close > 0.0 && dense > 0.0) {
		const float size = 0.03; // metres between two leaves
		vec2 grid = place / size;
		ivec2 cell = ivec2(floor(grid));
		float leaf = 0.0;
		float shade = 0.0;
		for (int i = 0; i < 9; i++) {
			ivec2 there = cell + ivec2(i % 3 - 1, i / 3 - 1);
			vec4 chances = cell_chances(there);
			if (chances.z > dense * 1.05)
				continue;
			float away = length(vec2(there) + 0.2 + chances.xy * 0.6 - grid);
			float inside = 1.0 - smoothstep(0.5, 0.62, away * (0.85 + 0.3 * chances.w));
			if (inside > leaf) {
				leaf = inside;
				shade = chances.w - 0.5 - away * 0.35;
			}
		}
		alpha = mix(alpha, leaf, close);
		bright = clamp(bright + shade * 0.6 * close, 0.0, 1.0);
	}
	return vec4(mix(weed_dark, weed_light, bright), alpha);
}

float pad_group_at(vec2 place)
{
	return textureLod(weed_noise, place / 330.0 + 0.7, 0.0).r
			+ textureLod(weed_noise, place / 47.0, 0.0).r * 0.4;
}

// The lily pads at a place in the world: round leaves with a notch, in groups where the water isn't
// deep.
vec4 lily_pads_at(vec3 surface, float pixel)
{
	vec2 place = surface.xz;
	if (pad_group_at(place) < 0.7)
		return vec4(0.0);
	const float size = 0.62; // metres between two
	vec2 grid = place / size;
	ivec2 cell = ivec2(floor(grid));
	vec4 pad = vec4(0.0);
	for (int i = 0; i < 9; i++) {
		ivec2 there = cell + ivec2(i % 3 - 1, i / 3 - 1);
		vec4 chances = cell_chances(there);
		vec2 middle = vec2(there) + 0.2 + chances.xy * 0.6;
		vec2 from_middle = grid - middle;
		if (dot(from_middle, from_middle) > 0.45)
			continue;
		// All of a pad goes by its middle, or it would be cut where the group ends.
		vec2 root = middle * size;
		float below = depth_below(vec3(root.x, surface.y, root.y));
		float many = smoothstep(0.74, 0.86, pad_group_at(root)) * smoothstep(0.25, 0.5, below)
				* (1.0 - smoothstep(2.5, 4.0, below));
		if (chances.z >= many * 0.85)
			continue;
		from_middle += 0.03 * vec2(sin(TIME * 0.5 + chances.x * TAU), cos(TIME * 0.4 + chances.y * TAU));
		float radius = mix(0.3, 0.56, fract(chances.w * 7.0));
		float away = length(from_middle) / radius;
		if (away > 1.1)
			continue;
		float soft = clamp(pixel / size / radius * 1.5, 0.02, 0.6);
		float turn = abs(fract(atan(from_middle.y, from_middle.x) / TAU + chances.w) - 0.5) * TAU;
		float notch = smoothstep(0.0, soft + 0.04, (turn - 0.2) * away);
		float solid = (1.0 - smoothstep(1.0 - soft, 1.0, away)) * notch;
		// Light veins run out from the stalk, and the oldest ones turn brown from the edge.
		float veins = smoothstep(0.75, 1.0, cos(turn * 9.0)) * (1.0 - 0.6 * away) * (1.0 - soft);
		float bright = 0.6 * fract(chances.w * 13.0) + 0.35 * veins
				+ 0.2 * smoothstep(0.85, 0.97, away) * (1.0 - soft);
		vec3 colour = mix(pad_dark, pad_light, clamp(bright, 0.0, 1.0));
		float brown = smoothstep(0.75, 1.0, fract(chances.w * 29.0)) * smoothstep(0.2, 1.0, away);
		colour = mix(colour, pad_old, brown * 0.8);
		pad = mix(pad, vec4(colour, 1.0), solid);
	}
	return pad;
}

// How far the rings of bubbles tilt the water. In each cell one bursts now and then.
vec2 bubble_rings(vec2 place, float below)
{
	const float size = 3.4; // metres
	const float pause = 11.0; // seconds from one bubble to the next in the same cell
	const float reach = 1.3; // metres that a ring grows to
	ivec2 cell = ivec2(floor(place / size));
	float ticks = TIME / pause + cell_chances(cell).x;
	ivec2 turn = ivec2(int(floor(ticks)) * 37, int(floor(ticks)) * 101);
	vec4 chances = cell_chances(cell + turn);
	if (chances.z > 0.4 || below < 0.2)
		return vec2(0.0);
	vec2 middle = (vec2(cell) + 0.5) * size + (chances.xy - 0.5) * (size - 2.0 * reach);
	float age = fract(ticks) * pause / 3.0; // it's gone after three seconds
	vec2 out_way = place - middle;
	float away = length(out_way);
	float ring = away - age * reach * 0.85;
	float wave = sin(ring * 42.0) * exp(-ring * ring * 130.0) * smoothstep(1.0, 0.3, age);
	return out_way / max(away, 0.01) * wave * 0.35;
}

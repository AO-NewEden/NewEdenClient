// SPDX-License-Identifier: GPL-3.0-only
// Draws every cell of a playfield's ground with its own tile. UV counts cells. Where the tiles show
// lava, it has cooled: a black crust that lies still, with the melt glowing in its cracks.
shader_type spatial;

#include "res://lava_melt.gdshaderinc"
#include "res://sky_depth.gdshaderinc"
#include "res://working_colour.gdshaderinc"
#include "res://tracks.gdshaderinc"

// One texel for each cell: the low and high byte of its layer, its array, and how it's turned.
uniform sampler2D cells : filter_nearest, repeat_disable;
// Tiles of the same size share an array.
uniform sampler2DArray tile_images[4] : source_color, filter_linear_mipmap_anisotropic, repeat_disable;
// How much of each cell is lava. Without any, all of it is black.
uniform sampler2D lava_shares : filter_linear, repeat_disable, hint_default_black;
// With white Christmas: how much snow each place can have, a texel for each snow_cell metres.
uniform bool has_snow = false;
uniform sampler2D snow_cover : filter_linear, repeat_disable, hint_default_black;
uniform float snow_cell = 1.0;

varying vec3 world;

void vertex()
{
	world = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

// Turns a place or a direction inside a cell into the tile's own. The original game's four ways.
vec2 turned(vec2 v, uint turn)
{
	switch (turn) {
	case 0u:
		return vec2(v.x, -v.y);
	case 1u:
		return vec2(-v.y, -v.x);
	case 2u:
		return vec2(-v.x, v.y);
	default:
		return vec2(v.y, v.x);
	}
}

// Neighbouring pixels can need different arrays, which graphics cards only allow in separate calls.
vec3 tile_color(uint array, vec3 place, vec2 slope_x, vec2 slope_y)
{
	switch (array) {
	case 0u:
		return textureGrad(tile_images[0], place, slope_x, slope_y).rgb;
	case 1u:
		return textureGrad(tile_images[1], place, slope_x, slope_y).rgb;
	case 2u:
		return textureGrad(tile_images[2], place, slope_x, slope_y).rgb;
	default:
		return textureGrad(tile_images[3], place, slope_x, slope_y).rgb;
	}
}

float crust_height(vec2 still)
{
	return noise(still / 11.0) * 0.6 + noise(still.yx / 3.7) * 0.3 + noise(still / 1.3) * 0.1;
}

// Winding lines, about a seventh of period apart. Returns how close this is to the middle of one:
// 1 there, and 0 from width on.
float crack(vec2 still, float period, float width)
{
	return clamp(1.0 - abs(noise(still / period) - 0.5) / width, 0.0, 1.0);
}

void fragment()
{
	ivec2 cell = clamp(ivec2(floor(UV)), ivec2(0), textureSize(cells, 0) - 1);
	uvec4 bytes = uvec4(round(texelFetch(cells, cell, 0) * 255.0));
	uint layer = bytes.x | bytes.y << 8u;
	uint turn = bytes.w;

	// Turn around the middle of the cell, so that the place stays between 0 and 1.
	vec2 place = turned(UV - vec2(cell) - 0.5, turn) + 0.5;

	// UV runs on from cell to cell, so its slope picks the right mipmap at their edges too.
	ALBEDO = tile_color(bytes.z, vec3(place, float(layer)), turned(dFdx(UV), turn),
			turned(dFdy(UV), turn));
	ROUGHNESS = 1.0;
	SPECULAR = 0.2;

	vec2 still = world.xz;
	float pixel = max(length(dFdx(still)), length(dFdy(still)));

	if (has_snow) {
		// The map counts z towards the north, as the game does; a point stands for each texel.
		vec2 game = vec2(world.x, -world.z) / snow_cell;
		float cover = texture(snow_cover, (game + 0.5) / vec2(textureSize(snow_cover, 0))).r;
		// None under anything (the sky-depth map); the ground's slope doesn't matter (Joe decided).
		float lying = open_sky(world, 0.3);
		// A ragged edge, but none where the map allows no snow at all.
		float ragged = noise(still / 6.0) * 0.5 + noise(still / 1.7) * 0.2 - 0.35;
		float snow = smoothstep(0.25, 0.7, cover * lying + ragged) * step(0.004, cover);
		vec3 white = working(vec3(0.8, 0.83, 0.88)) * (0.94 + 0.08 * noise(still / 0.9));
		if (track_width > 0.0 && snow > 0.0)
			press_snow(still, snow, mat3(VIEW_MATRIX), white, NORMAL);
		ALBEDO = mix(ALBEDO, white, snow);
		ROUGHNESS = mix(ROUGHNESS, 0.8, snow);
		SPECULAR = mix(SPECULAR, 0.4, snow);
	}

	float share = texture(lava_shares, UV / vec2(textureSize(cells, 0))).r;
	if (share > 0.0) {
		float ragged = noise(still / 37.0) * 0.6 + noise(still / 9.0) * 0.4 - 0.5;
		float cooled = smoothstep(0.22, 0.5, share + ragged * 0.6);

		// Slabs that catch the light on one side.
		float lit = crust_height(still) - crust_height(still + vec2(0.16, 0.12));
		float grain = clamp(noise(still / 2.3) * 0.5 + lit * 5.0, 0.0, 1.0);
		vec3 crust = working(mix(crust_dark * 0.6, crust_light, grain));

		// The painted lava goes, also where little of it is left; judged in sRGB, as it was painted.
		vec3 tile = from_working(ALBEDO);
		float painted = clamp((tile.r - max(tile.g, tile.b) * 1.3) * 10.0, 0.0, 1.0);
		ALBEDO = mix(ALBEDO, crust, max(painted, cooled));

		// A few streams that froze last, and thin cracks around them.
		vec2 bent = still + (vec2(noise(still / 23.0), noise(still.yx / 23.0 + 0.3)) - 0.5) * 5.0;
		float alive = smoothstep(0.3, 0.7, noise(still / 90.0 + 0.4)) * cooled;
		float stream = crack(bent, 95.0, mix(0.015, 0.06, alive));
		float near = crack(bent, 95.0, 0.2);
		float thin = crack(bent + 7.0, 21.0, 0.035) * smoothstep(0.35, 0.65, noise(still / 31.0));
		float broken = smoothstep(0.3, 0.6, noise(still / 4.1) + near * 0.25);
		float heat = max(stream * 1.1, thin * 0.75) * broken;
		// The glow comes and goes slowly, as the crust cools and tears.
		heat *= 0.75 + 0.35 * noise(still / 45.0 + TIME * 0.004);

		vec3 light = glow_of(clamp(heat, 0.0, 1.0)) * smoothstep(0.08, 0.35, heat);
		light += vec3(0.16, 0.008, 0.0) * near * near * (0.3 + 0.7 * alive);
		// From afar the cracks are too thin to show one by one.
		light = mix(light, vec3(0.16, 0.012, 0.001), smoothstep(0.4, 2.5, pixel));
		EMISSION = working(light) * cooled * brightness;
	}
}

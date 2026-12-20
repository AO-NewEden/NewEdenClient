// SPDX-License-Identifier: GPL-3.0-only
// Draws every cell of a playfield's ground with its own tile. UV counts cells.
shader_type spatial;

// One texel for each cell: the low and high byte of its layer, its array, and how it's turned.
uniform sampler2D cells : filter_nearest, repeat_disable;
// Tiles of the same size share an array.
uniform sampler2DArray tile_images[4] : source_color, filter_linear_mipmap_anisotropic, repeat_disable;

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
}

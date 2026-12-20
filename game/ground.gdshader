// SPDX-License-Identifier: GPL-3.0-only
// Draws every cell of a playfield's ground with its own tile. UV counts cells.
shader_type spatial;

// One texel for each cell: the low byte of its tile, then the high byte.
uniform sampler2D cells : filter_nearest, repeat_disable;
uniform sampler2DArray tile_images : source_color, filter_linear_mipmap_anisotropic, repeat_disable;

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

void fragment()
{
	ivec2 cell = clamp(ivec2(floor(UV)), ivec2(0), textureSize(cells, 0) - 1);
	uvec2 bytes = uvec2(round(texelFetch(cells, cell, 0).rg * 255.0));
	uint tile = bytes.x | (bytes.y & 0x3fu) << 8u;
	uint turn = bytes.y >> 6u;

	// Turn around the middle of the cell, so that the place stays between 0 and 1.
	vec2 place = turned(UV - vec2(cell) - 0.5, turn) + 0.5;

	// UV runs on from cell to cell, so its slope picks the right mipmap at their edges too.
	ALBEDO = textureGrad(tile_images, vec3(place, float(tile)), turned(dFdx(UV), turn),
			turned(dFdy(UV), turn)).rgb;
	ROUGHNESS = 1.0;
	SPECULAR = 0.2;
}

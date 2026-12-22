// SPDX-License-Identifier: GPL-3.0-only
// Snow on leaves: a pass over a leaf material that lays snow along the top edge of each leaf on
// the card's picture, and over the leaves of cards that lie flat, most on the canopy's outer
// leaves. Seen from below, a card shows its green underside. None lies under a roof (the
// sky-depth map) or near lava (the snow-free map).

#include "res://sky_depth.gdshaderinc"
#include "res://working_colour.gdshaderinc"

// Not repeated: at a card's edge, the far edge's leaves would show as a line.
uniform sampler2D albedo_texture : source_color, filter_linear_mipmap_anisotropic, repeat_disable,
		hint_default_white;
// For cut-out leaves: what of the picture is less solid than this has no leaf. At 0 the leaves are
// blended, and the snow is as solid as the leaf under it.
uniform float alpha_cut = 0.0;

// How much snow each place can have, a texel for each snow_cell metres, in the game's coordinates.
uniform sampler2D snow_cover : filter_linear, repeat_disable, hint_default_black;
uniform float snow_cell = 1.0;
uniform sampler2D snow_noise : filter_linear_mipmap, repeat_enable;

varying vec3 world;

void vertex()
{
	world = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

// How solid the leaf is at a place on the picture: cut-out leaves are all or nothing.
float solid(vec2 uv, vec2 ddx, vec2 ddy)
{
	float a = textureGrad(albedo_texture, uv, ddx, ddy).a;
	return alpha_cut > 0.0 ? smoothstep(alpha_cut - 0.15, alpha_cut + 0.15, a)
						   : smoothstep(0.25, 0.75, a);
}

void fragment()
{
	vec2 ddx = dFdx(UV);
	vec2 ddy = dFdy(UV);
	float leaf = solid(UV, ddx, ddy);

	// The card's side that is seen, and the clump's smooth normal on that side: many of the
	// models' own normals point the wrong way.
	vec3 card = normalize(cross(dFdx(world), dFdy(world)));
	if (dot(card, CAMERA_POSITION_WORLD - world) < 0.0)
		card = -card;
	vec3 clump = normalize((INV_VIEW_MATRIX * vec4(NORMAL, 0.0)).xyz);
	if (dot(clump, card) < 0.0)
		clump = -clump;
	float up = mix(card.y, clump.y, 0.5);

	// Which way is up on the picture: the height's gradient over the card, from how the screen
	// maps to both. A step of `rise` on the picture climbs a metre.
	mat2 screenToUv = mat2(ddx, ddy);
	vec2 rise = vec2(0.0);
	if (abs(determinant(screenToUv)) > 1e-12) {
		vec2 gradient = inverse(transpose(screenToUv)) * vec2(dFdx(world.y), dFdy(world.y));
		rise = gradient / max(dot(gradient, gradient), 1e-8);
		rise *= min(1.0, 0.5 / max(length(rise), 1e-6)); // no further than half the picture a metre
	}

	// On a card that stands up, snow lies along the top edge of each leaf, a few centimetres
	// thick, and caps over it a little; on a card that lies flat it covers the leaves.
	float above = min(solid(UV + rise * 0.012, ddx, ddy), solid(UV + rise * 0.025, ddx, ddy));
	float under = solid(UV - rise * 0.012, ddx, ddy);
	float rim = max(leaf * (1.0 - above), (1.0 - leaf) * under * 0.9);
	float lying = smoothstep(0.55, 0.85, up) * leaf;
	float shape = max(rim, lying) * smoothstep(-0.5, -0.1, up); // none on undersides

	vec2 game = vec2(world.x, -world.z) / snow_cell;
	float allowed = texture(snow_cover, (game + 0.5) / vec2(textureSize(snow_cover, 0))).r;
	// Snow lies where the snowfall reaches: on the canopy's outer leaves, the most at its top,
	// which the sky-depth map holds as the leaves' height, and less on the leaves deeper in.
	// It gathers in clumps a metre or so across, with bare green between them.
	// Read from all three sides, so the clumps are round and don't run in streaks along any card.
	// The noise has about eight bumps across its picture, so 8 m a picture makes them a metre.
	float patchy = texture(snow_noise, world.xz / 8.0).r * 0.5 + texture(snow_noise, world.xy / 8.0).r
			* 0.25 + texture(snow_noise, world.zy / 8.0).r * 0.25;
	float below = max(sky_top(world) - world.y, 0.0);
	float reach = 1.0 - smoothstep(0.1, 0.9, below);
	float snow = shape * smoothstep(0.45, 0.55, patchy * (0.6 + 0.5 * reach)) * step(0.5, allowed);

	ALBEDO = working(vec3(0.86, 0.88, 0.92));
	ROUGHNESS = 0.8;
	ALPHA = snow * 0.95;
}

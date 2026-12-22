// SPDX-License-Identifier: GPL-3.0-only
// The snow cover over an object (makeSnowCover()). Where something covers it from the sky (the
// sky-depth map), or no snow may lie (the snow-free map, near lava), it sinks out of sight into the
// surface below; elsewhere it gets lumps, and snow's soft white look with a fine grain.
shader_type spatial;
render_mode cull_back;

#include "res://sky_depth.gdshaderinc"
#include "res://working_colour.gdshaderinc"

// How much snow each place can have, a texel for each snow_cell metres, in the game's coordinates.
uniform sampler2D snow_cover : filter_linear, repeat_disable, hint_default_black;
uniform float snow_cell = 1.0;
uniform sampler2D snow_noise : filter_linear_mipmap, repeat_enable;

varying vec3 world;

float noise_at(vec2 place, float size)
{
	return textureLod(snow_noise, place / size, 0.0).r;
}

float snow_allowed(vec3 place)
{
	vec2 game = vec2(place.x, -place.z) / snow_cell;
	return textureLod(snow_cover, (game + 0.5) / vec2(textureSize(snow_cover, 0)), 0.0).r;
}

void vertex()
{
	mat3 turn = mat3(MODEL_MATRIX);
	float scale = length(turn[1]);
	vec3 place = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	// UV2.x: how far the vertex is above the surface the snow lies on, in the model's units.
	float height = UV2.x * scale;
	vec3 base = place - vec3(0.0, height, 0.0);
	float open = step(0.5, snow_allowed(base)) * open_sky(base, 0.3);
	float lumps = 0.85 + 0.2 * noise_at(place.xz, 1.7) + 0.1 * noise_at(place.xz + 7.3, 0.6);
	vec3 shift = vec3(0.0, mix(-height, height * (lumps - 1.0), open), 0.0);
	VERTEX += transpose(turn) * shift / (scale * scale);
	world = place + shift;
}

void fragment()
{
	vec3 facing = normalize((INV_VIEW_MATRIX * vec4(NORMAL, 0.0)).xyz);
	vec3 tilt = vec3(texture(snow_noise, world.xz / 0.21).r - 0.5, 0.0,
			texture(snow_noise, world.zx / 0.19).r - 0.5);
	float grain = texture(snow_noise, world.xz / 0.9).r;
	ALBEDO = working(vec3(0.86, 0.88, 0.92)) * (0.96 + 0.04 * grain);
	ROUGHNESS = 0.8;
	SPECULAR = 0.4;
	NORMAL = normalize((VIEW_MATRIX * vec4(facing + tilt * 0.25, 0.0)).xyz);
}

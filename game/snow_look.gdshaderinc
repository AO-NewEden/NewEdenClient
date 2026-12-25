// SPDX-License-Identifier: GPL-3.0-only
// What lying snow looks like, on the ground and in the snow covers of objects: deep and soft, in
// slow swells with wind ripples on them, which only the light shows (the ground keeps its height,
// Joe decided), a soft white with a fine grain, and glints where tiny crystals catch the sun.

uniform sampler2D snow_noise : filter_linear_mipmap, repeat_enable;

// One tile of the noise is about eight of its blobs wide.
float snow_noise_at(vec2 place, float tile)
{
	return texture(snow_noise, place / tile).r;
}

// The height of the snow's swells and ripples at a level place, in metres.
float snow_relief(vec2 place)
{
	// The wind lays its ripples across one way: stretched noise, turned.
	vec2 wind = vec2(place.x * 0.8 + place.y * 0.6, place.y * 0.8 - place.x * 0.6);
	return snow_noise_at(place, 40.0) * 0.5 + snow_noise_at(place + 3.7, 11.0) * 0.12
			+ snow_noise_at(wind * vec2(1.0, 0.25), 3.0) * 0.025;
}

// The snow's surface normal, in world space, from the surface's own (normal) at a place: the
// swells and ripples tilt it as far as up says it is level. pixel: metres a pixel spans there, so
// that what is too fine to see fades away instead of flickering.
vec3 snow_normal(vec3 normal, vec2 place, float pixel)
{
	const float step_size = 0.2;
	float here = snow_relief(place);
	vec2 slope = vec2(snow_relief(place + vec2(step_size, 0.0)) - here,
			snow_relief(place + vec2(0.0, step_size)) - here) / step_size;
	slope *= 1.0 - smoothstep(0.3, 3.0, pixel) * 0.7;
	float level = clamp(normal.y, 0.0, 1.0);
	return normalize(normal - vec3(slope.x, 0.0, slope.y) * level);
}

vec3 snow_albedo(vec2 place)
{
	return vec3(0.86, 0.88, 0.92) * (0.95 + 0.05 * snow_noise_at(place, 0.9));
}

// From 0 to 1: how much a crystal at the place catches the light, as glints of the sun. Too small
// to see, from afar.
float snow_glint(vec2 place, float pixel)
{
	float crystal = snow_noise_at(place, 0.35);
	return smoothstep(0.7, 0.76, crystal) * (1.0 - smoothstep(0.02, 0.08, pixel));
}

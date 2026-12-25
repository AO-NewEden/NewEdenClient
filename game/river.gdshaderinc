// SPDX-License-Identifier: GPL-3.0-only
// What shows that a river flows: small waves that ride on it, carried along by its current, as
// Waterways' river.shader (Kasper Arnklit Frandsen, MIT) draws them. Needs water.gdshaderinc.

// The rivers' simulated water, a texel for each corner of their cells: its level, the speed it runs
// at in metres a second, and its foam, which is below zero where there is none. RiverWater draws
// it, see src/client/river_water_kernels.h.
uniform sampler2D river_picture : filter_nearest, repeat_disable;
uniform bool has_rivers = false;
uniform float river_cell = 1.0; // metres, of the river with the finest ones
uniform sampler2D river_noise : filter_linear_mipmap_anisotropic, repeat_enable;

// The water at a place in the picture, between its texels, as far as they have any.
vec4 river_water_at(vec2 place)
{
	ivec2 size = textureSize(river_picture, 0);
	ivec2 first = ivec2(floor(place));
	vec2 part = place - vec2(first);
	vec4 sum = vec4(0.0);
	float all = 0.0;
	for (int i = 0; i < 4; i++) {
		ivec2 next = ivec2(i & 1, i >> 1);
		ivec2 texel = first + next;
		vec2 shares = mix(1.0 - part, part, vec2(next));
		float share = shares.x * shares.y;
		if (share <= 0.0 || any(lessThan(texel, ivec2(0))) || any(greaterThanEqual(texel, size)))
			continue;
		vec4 water = texelFetch(river_picture, texel, 0);
		if (water.a >= 0.0) {
			sum += water * share;
			all += share;
		}
	}
	return all > 0.0 ? sum / all : vec4(0.0, 0.0, 0.0, -1.0);
}

// The way up from the water's surface there. Its rows run against Godot's z.
vec3 river_normal_at(vec2 place, float level, float cell)
{
	vec4 sides = vec4(level);
	const vec2 ways[4] = {vec2(-1.0, 0.0), vec2(1.0, 0.0), vec2(0.0, -1.0), vec2(0.0, 1.0)};
	for (int i = 0; i < 4; i++) {
		vec4 water = river_water_at(place + ways[i]);
		if (water.a >= 0.0)
			sides[i] = water.r;
	}
	return normalize(vec3(sides.x - sides.y, 2.0 * cell, sides.w - sides.z));
}

struct River
{
	vec2 tilt; // of its waves
};

// Waterways' FlowUVW: where the waves are read in one of two phases, carried along by the current
// for one phase and then started anew, jumped on so that they don't repeat; z is how much this
// phase counts, so that each starts and ends unseen while the other covers for it.
vec3 river_flow_uvw(vec2 place, vec2 speed, vec2 jump, float turn, float time, bool second)
{
	float offset = second ? 0.5 : 0.0;
	float progress = fract(time + offset);
	vec3 uvw;
	uvw.xy = place - speed * turn * (progress - 0.5) + offset + (time - progress) * jump;
	uvw.z = 1.0 - abs(1.0 - 2.0 * progress);
	return uvw;
}

River river_at(vec2 place, vec2 speed)
{
	const float turn = 3.5; // seconds a phase lasts
	const float wave = 3.3; // metres across the larger waves; the smaller are half that
	// As tall as the three sizes of waves this river had before, added up (0.8, 1 and 0.6).
	const float WAVE_HEIGHT = 1.41;
	// The pictures repeat, and rivers often run along the map's axes, so they are turned.
	const mat2 askew = mat2(vec2(0.85, 0.527), vec2(-0.527, 0.85));
	// Not everywhere at the same moment, or all of the river would pulse (Waterways' noise in the
	// flow map's alpha).
	float time = TIME / turn + texture(river_noise, place / 1900.0).r * 2.0;
	vec3 a = river_flow_uvw(place, speed, vec2(0.24, 0.2083333) * wave, turn, time, false);
	vec3 b = river_flow_uvw(place, speed, vec2(0.24, 0.2083333) * wave, turn, time, true);
	// Two phases of different waves, weighted to add up to one, would be lower than one wave, and
	// so would the two sizes mixed; each is raised back to a single wave's height.
	vec2 level1 = (ripple(askew * a.xy / wave) * a.z + ripple(askew * b.xy / wave) * b.z)
			/ length(vec2(a.z, b.z));
	vec3 a2 = river_flow_uvw(place, speed, vec2(0.20, 0.25) * wave, turn, time, false);
	vec3 b2 = river_flow_uvw(place, speed, vec2(0.20, 0.25) * wave, turn, time, true);
	vec2 level2 = (ripple(askew * a2.xy * 2.0 / wave) * a2.z + ripple(askew * b2.xy * 2.0 / wave) * b2.z)
			/ length(vec2(a2.z, b2.z));
	return River((level1 * 0.65 + level2 * 0.35) / length(vec2(0.65, 0.35)) * WAVE_HEIGHT);
}

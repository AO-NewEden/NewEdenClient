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

// How near the river is to things that stand in it (RiverGrid::standing), 1 at them: a finer picture
// over all of river_picture, from that picture's first corner to its last.
uniform sampler2D river_standing : filter_linear, repeat_disable;
uniform bool has_standing = false;

// The same at a place in river_picture, for the water that is there now: how near it is to one, or came
// past one in the last seconds, less the longer ago that is. So it trails away down the current.
// Cell is metres between two of river_picture's texels there.
float river_standing_at(vec2 place, vec2 speed, float cell)
{
	const int Steps = 8;
	const float Each = 1.2; // seconds
	vec2 size = vec2(textureSize(river_picture, 0));
	vec2 back = vec2(-speed.x, speed.y) * Each / cell; // its rows run against Godot's z
	float most = 0.0;
	for (int i = 0; i < Steps; i++) {
		float near = textureLod(river_standing, (place + back * float(i)) / size, 0.0).r;
		near *= 1.0 - float(i) / float(Steps);
		most = max(most, near * near);
	}
	return most;
}

struct River
{
	vec2 tilt; // of its waves
};

// How many metres farther than the river does water has come in some seconds, that has fallen that many
// metres down a fall: it ran along with the river up to the lip, and has sped up since. That begins
// with no jump at the lip, where the pattern of the two would come apart in a line.
float river_fallen_ahead(float fallen, float seconds)
{
	const float gravity = 9.81;
	const float at_lip = 2.5; // metres a second; if slower, the pattern would be drawn out into streaks
	float fast = sqrt(at_lip * at_lip + 2.0 * gravity * fallen);
	float falling = min(seconds, (fast - at_lip) / gravity);
	return (fast - at_lip) * falling - 0.5 * gravity * falling * falling;
}

// Waterways' FlowUVW: where the waves are read in one of two phases, carried along by the current
// for one phase and then started anew, jumped on so that they don't repeat; z is how much this
// phase counts, so that each starts and ends unseen while the other covers for it. Speed is the
// river's; fall is the way that a fall runs in, and how many metres the water has fallen, or 0.
vec3 river_flow_uvw(vec2 place, vec2 speed, vec3 fall, vec2 jump, float turn, float time, bool second)
{
	float offset = second ? 0.5 : 0.0;
	float progress = fract(time + offset);
	vec3 uvw;
	uvw.xy = place - speed * turn * (progress - 0.5) + offset + (time - progress) * jump;
	if (fall.z > 0.0)
		uvw.xy -= fall.xy * river_fallen_ahead(fall.z, turn * progress);
	uvw.z = 1.0 - abs(1.0 - 2.0 * progress);
	return uvw;
}

River river_at(vec2 place, vec2 speed, vec3 fall)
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
	vec3 a = river_flow_uvw(place, speed, fall, vec2(0.24, 0.2083333) * wave, turn, time, false);
	vec3 b = river_flow_uvw(place, speed, fall, vec2(0.24, 0.2083333) * wave, turn, time, true);
	// Two phases of different waves, weighted to add up to one, would be lower than one wave, and
	// so would the two sizes mixed; each is raised back to a single wave's height.
	vec2 level1 = (ripple(askew * a.xy / wave) * a.z + ripple(askew * b.xy / wave) * b.z)
			/ length(vec2(a.z, b.z));
	vec3 a2 = river_flow_uvw(place, speed, fall, vec2(0.20, 0.25) * wave, turn, time, false);
	vec3 b2 = river_flow_uvw(place, speed, fall, vec2(0.20, 0.25) * wave, turn, time, true);
	vec2 level2 = (ripple(askew * a2.xy * 2.0 / wave) * a2.z + ripple(askew * b2.xy * 2.0 / wave) * b2.z)
			/ length(vec2(a2.z, b2.z));
	return River((level1 * 0.65 + level2 * 0.35) / length(vec2(0.65, 0.35)) * WAVE_HEIGHT);
}

// The pattern of the foam, around 0: patches some metres wide, of threads around the bubbles' holes.
float foam_lace(vec2 place)
{
	float patches = texture(river_noise, place / 19.0).r - 0.5;
	float holes = texture(river_noise, place.yx / 5.7 + 0.31).r;
	float fine = texture(river_noise, place / 2.3 + 0.67).r - 0.5;
	float threads = 0.5 - smoothstep(0.0, 0.16, abs(holes - 0.5));
	return patches * 0.9 + threads * 0.3 + fine * 0.35;
}

// How much of the water foam covers at a place, from 0 to 1, where it is as thick as that, from 0 to
// 1. The current carries it along as it does the waves. Thick foam closes; as it thins out it opens
// into threads, and then only the middles of its patches are left, which the water shows through.
// Bright is how much light its bubbles catch there, from 0 to 1: less in the hollows between them.
float river_foam_at(vec2 place, vec2 speed, vec3 fall, float thick, out float bright)
{
	const float turn = 3.5; // seconds a phase lasts, as for the waves
	float time = TIME / turn + texture(river_noise, place / 1900.0).r * 2.0;
	vec3 a = river_flow_uvw(place, speed, fall, vec2(3.1, 2.3), turn, time, false);
	vec3 b = river_flow_uvw(place, speed, fall, vec2(3.1, 2.3), turn, time, true);
	float lace = (foam_lace(a.xy) * a.z + foam_lace(b.xy) * b.z) / length(vec2(a.z, b.z));
	float bubbles = texture(river_noise, a.xy / 0.9).r * a.z + texture(river_noise, b.xy / 0.9).r * b.z;
	bright = clamp(0.5 + lace * 0.9 + (bubbles - 0.5) * 1.1, 0.0, 1.0);
	float least = mix(0.45, -0.75, thick);
	return smoothstep(least, least + 0.5, lace) * mix(0.3, 0.95, smoothstep(0.0, 0.5, thick))
			* smoothstep(0.0, 0.1, thick);
}

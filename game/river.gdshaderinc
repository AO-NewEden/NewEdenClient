// SPDX-License-Identifier: GPL-3.0-only
// What shows that a river flows: small waves that ride on it, carried along by its current, as
// Waterways' river.shader (Kasper Arnklit Frandsen, MIT) draws them. Needs water.gdshaderinc, and
// cell_at() from sea_map.gdshaderinc.

uniform sampler2D flow_map : filter_linear, repeat_disable; // see src/data/liquid_flow.h
uniform bool has_flow = false;
uniform sampler2D river_noise : filter_linear_mipmap_anisotropic, repeat_enable;

// How fast the water runs at a place, in metres a second.
vec2 river_speed_at(vec2 place)
{
	if (!has_flow)
		return vec2(0.0);
	return texture(flow_map, (cell_at(place) + 0.5) / vec2(textureSize(flow_map, 0))).rg;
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

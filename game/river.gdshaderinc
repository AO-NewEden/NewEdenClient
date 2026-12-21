// SPDX-License-Identifier: GPL-3.0-only
// What shows that a river flows: small, choppy waves that ride on it, and smoother streaks between
// them, drawn out the way it runs. Needs water.gdshaderinc, and cell_at() from sea_map.gdshaderinc.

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
	float streaks; // from 0 to 1, where the current draws lines
};

// The pattern can't simply be moved by the speed, as that differs from place to place, and would
// draw it out more and more. So it only goes along for some seconds, and starts anew while a second
// one, half a turn later, covers for it.
River river_at(vec2 place, vec2 speed)
{
	const float turn = 3.5; // seconds
	// The pictures repeat, and rivers often run along the map's axes, so they are turned.
	const mat2 askew = mat2(vec2(0.85, 0.527), vec2(-0.527, 0.85));
	vec2 way = normalize(speed + vec2(1e-5));
	// Not everywhere at the same moment, or all of the river would pulse. It changes slowly over the
	// river, as it bends the pattern.
	float late = texture(river_noise, place / 1900.0).r * 2.0;
	River river = River(vec2(0.0), 0.0);
	float all = 0.0;
	for (int i = 0; i < 2; i++) {
		float phase = fract(TIME / turn + late + float(i) * 0.5);
		float share = 1.0 - abs(phase * 2.0 - 1.0);
		vec2 moved = askew * (place - speed * (phase - 0.5) * turn) + float(i) * 23.7;
		vec2 along = askew * way;
		vec2 waves = ripple(moved / 6.1) * 0.8 + ripple(moved.yx / 3.3) + ripple(moved / 1.7) * 0.6;
		// Averaging along the current leaves only what is drawn out along it.
		float wide = 0.0;
		float fine = 0.0;
		for (int j = -3; j <= 3; j++) {
			wide += texture(river_noise, (moved + along * float(j) * 1.8) / 31.0).r;
			fine += texture(river_noise, (moved.yx + along.yx * float(j) * 0.9) / 9.0).r;
		}
		river.tilt += waves * share;
		river.streaks += smoothstep(0.4, 0.6, (wide * 0.5 + fine * 0.5) / 7.0) * share;
		all += share * share;
	}
	river.tilt /= sqrt(all); // two halves of different waves would be lower than one
	return river;
}

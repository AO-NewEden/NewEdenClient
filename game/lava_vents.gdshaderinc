// SPDX-License-Identifier: GPL-3.0-only
// When the hot spots in lava burst. lava.gdshader and lava_burst.gdshader share it, so that a spot
// swells just when its flame shoots up.

// How long a burst's flame lasts, in seconds.
const float BURST_LENGTH = 2.6;

float chance_of(float one, float two)
{
	return fract(sin(one * 127.1 + two * 311.7) * 43758.5453);
}

// Every vent has its own rhythm, and bursts at a random moment of each round, or not at all. Returns
// the seconds since the burst of this round began, below zero before it, and its force, from 0 for
// none to 1.
vec2 burst_of(float chance, float time)
{
	float round_length = mix(9.0, 20.0, chance);
	float rounds = time / round_length + chance * 23.0;
	float round_number = mod(floor(rounds), 977.0);
	float start = chance_of(round_number, chance * 7.0) * (round_length - BURST_LENGTH - 4.0);
	float force = chance_of(round_number + 0.5, chance * 13.0);
	return vec2(fract(rounds) * round_length - start,
			force < 0.3 ? 0.0 : mix(0.45, 1.0, (force - 0.3) / 0.7));
}

// SPDX-License-Identifier: GPL-3.0-only
// The aurora in the northern sky: sheets of light that hang high in the air, and glow. Seen from the
// ground they are ribbons and curtains, which fold where a sheet bends back. They stay in the north,
// but wave after wave runs along them, so they weave across the sky.
//
// A place on the map above us is in heights of the sheets' foot: x to the east, y to the north.

uniform float aurora : hint_range(0.0, 1.0) = 0.0;
uniform int aurora_kind = 0; // see AuroraKind in src/data/aurora.h
uniform float aurora_shape = 0.0; // of this night, from 0 to 1
uniform float aurora_seconds = 0.0; // starts again after an hour, which can't be seen

// For each kind.
const int aurora_sheets[5] = {3, 2, 1, 2, 2};
const float aurora_north[5] = {1.8,1.9, 2.5, 2.1, 2.1}; // how far away the first sheet is
const float aurora_apart[5] = {0.95, 1.1, 0.0, 1.0, 1.0}; // the sheets, from each other
const float aurora_bend[5] = {0.6, 0.42, 0.3, 0.38, 0.38}; // how far they wind
const float aurora_fold[5] = {0.5, 0.35, 0.12, 0.25, 0.25};
const float aurora_width[5] = {0.1, 0.08, 0.16, 0.1, 0.1};
const float aurora_top[5] = {1.75, 3.4, 3.8, 4.0, 4.0}; // where the last of the light ends
const float aurora_foot[5] = {0.16, 0.3, 0.22, 0.22, 0.22}; // how tall the foot's glow is
const float aurora_rays[5] = {0.25, 0.7, 0.95, 0.95, 0.95}; // and that of the rays above it
const float aurora_ray_light[5] = {0.45, 0.6, 0.75, 0.8, 0.8};
const float aurora_streaks[5] = {0.35, 0.75, 0.9, 0.85, 0.85}; // how much the rays stand apart
const float aurora_spread[5] = {0.0, 0.05, 0.3, 0.1, 0.1}; // how much they lean outwards
const vec3 aurora_foot_colour[5] = {vec3(0.05, 1.0, 0.22), vec3(0.1, 1.0, 0.15), vec3(1.0, 0.85, 0.4),
		vec3(0.08, 1.0, 0.3), vec3(0.12, 1.0, 0.2)};
const vec3 aurora_ray_colour[5] = {vec3(0.01, 0.6, 0.4), vec3(0.02, 0.75, 0.13),vec3(1.0, 0.16, 0.5),
		vec3(0.5, 0.14, 1.0), vec3(1.0, 0.06, 0.14)};

// A turn of a wave that comes back so many times an hour.
float aurora_turn(float an_hour)
{
	return aurora_seconds / 3600.0 * an_hour * TAU;
}

// How far north of a sheet a place is.
float beyond_sheet(vec2 place, int sheet)
{
	float own = float(sheet) * 2.4 + aurora_shape * 40.0;
	float along = place.x + aurora_fold[aurora_kind] * (sin(place.y * 2.3 + own + aurora_turn(47.0))
			+ 0.4 * sin(place.y * 4.1 - own - aurora_turn(83.0)));
	float path = aurora_north[aurora_kind] + float(sheet) * aurora_apart[aurora_kind]
			+ aurora_bend[aurora_kind] * (0.65 * sin(along * 0.8 + own * 1.3 + aurora_turn(38.0))
			+ 0.4 * sin(along * 1.9 - own * 0.7 - aurora_turn(61.0))
			+ 0.1 * sin(along * 5.3 + own + aurora_turn(172.0)));
	return place.y - path;
}

// The light of a sheet between two heights in the direction of a look. From and to are how far beyond
// the sheet that look is at both. This is exact as long as the sheet is straight between them, so a
// few steps are enough for a smooth picture.
float sheet_between(float from, float to, float width)
{
	float across = to - from;
	if (abs(across) < width * 0.02) {
		float near = tanh(from / width);
		return 1.0 - near * near;
	}
	return width * (tanh(to / width) - tanh(from / width)) / across;
}

// The aurora's light in a direction, in Godot's world. Steps is how many there are to the top of the
// tallest ones. Each costs a look at every sheet.
vec3 aurora_light(vec3 eye, int steps)
{
	if (aurora <= 0.0 || eye.z > -0.02 || eye.y < 0.03)
		return vec3(0.0);
	int kind = aurora_kind;
	vec2 look = vec2(eye.x, -eye.z) / eye.y; // how far it goes over the map for each height
	float top = aurora_top[kind];
	float width = aurora_width[kind];
	vec3 light = vec3(0.0);
	for (int sheet = 0; sheet < aurora_sheets[kind]; sheet++) {
		// The part of the look that can come near the sheet, however that winds.
		float middle = aurora_north[kind] + float(sheet) * aurora_apart[kind];
		float reach = aurora_bend[kind] * 1.15 + width * 12.0;
		float lowest_height = clamp((middle - reach) / look.y, 1.0, top);
		float highest = clamp((middle + reach) / look.y, 1.0, top);
		// Shorter ones to the sides, where a look runs along the sheet and its folds.
		float step_height = 3.0 / (float(steps) * clamp(0.75 + 0.35 * abs(look.x), 1.0, 2.5));
		int count = int(ceil((highest - lowest_height) / step_height));
		float height = lowest_height;
		vec2 place = look * height;
		place.x /= 1.0 + aurora_spread[kind] * (height - 1.0);
		if (count == 0 || abs(place.x) > 9.0)
			continue;
		float from = beyond_sheet(place, sheet);
		for (int i = 1; i <= count; i++) {
			float next_height = min(lowest_height + float(i) * step_height, highest);
			vec2 next = look * next_height;
			next.x /= 1.0 + aurora_spread[kind] * (next_height - 1.0);
			float to = beyond_sheet(next, sheet);

			// A narrow sheet, and the wide glow around it.
			float narrow = sheet_between(from, to, width);
			float glow = narrow + 0.16 * sheet_between(from, to, width * 5.0);
			if (glow > 0.002) {
				// Where this look goes through the sheet, or comes closest to it. Beside the sheet
				// that's the middle, or there would be an edge where it turns towards the sheet.
				float across = to - from;
				float through = clamp(0.5 - 0.5 * (from + to) * across
						/ (across * across + width * width), 0.0, 1.0);
				float above = mix(height, next_height, through) - 1.0;
				float along = mix(place.x, next.x, through);
				float own = float(sheet) * 1.9 + aurora_shape * 60.0;
				// A look that runs along the sheet sees many rays in one step, and so their average.
				float seen = (next.x - place.x) * min(1.0, 2.0 * width / max(abs(across), 1e-4));
				vec4 waves = vec4(4.3, 9.7, 17.3, 31.1);
				vec4 many = vec4(0.2, 0.16, 0.12, 0.08) * exp(-waves * waves * seen * seen / 10.0);
				float rays = 0.5 + dot(many, sin(along * waves + own * vec4(1.0, -1.7, 2.3, -0.6)
						+ vec4(aurora_turn(67.0), -aurora_turn(103.0), aurora_turn(151.0),
						-aurora_turn(211.0))));
				float patches = 0.5 + 0.3 * sin(along * 0.7 + own * 2.1 - aurora_turn(29.0))
						+ 0.2 * sin(along * 1.7 - own + aurora_turn(43.0));
				rays = mix(1.0, smoothstep(0.15, 0.85, rays) * 1.6, aurora_streaks[kind]);
				rays = mix(0.7, rays, smoothstep(0.3, 0.9, narrow / glow)); // the wide glow has none
				float tall = aurora_rays[kind] * (0.45 + 0.6 * rays);
				vec3 colour = aurora_foot_colour[kind] * smoothstep(-0.02, 0.1, above)
						* exp(-above / aurora_foot[kind]) * (0.55 + 0.45 * rays);
				colour += aurora_ray_colour[kind] * aurora_ray_light[kind] * rays
						* smoothstep(0.0, 0.35, above) * exp(-above / tall)
						* (1.0 - smoothstep(0.6, 1.0, above / (top - 1.0)));
				colour *= mix(0.25, 1.25, smoothstep(0.1, 0.9, patches));
				colour *= exp(-along * along / 16.0); // only in the north
				light += colour * glow * (next_height - height);
			}
			height = next_height;
			place = next;
			from = to;
		}
	}
	// Never brighter than white, and lost in the thick air near the horizon.
	return (vec3(1.0) - exp(-light * 4.5)) * aurora * smoothstep(0.03, 0.2, eye.y);
}

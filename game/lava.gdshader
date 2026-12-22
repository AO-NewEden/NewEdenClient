// SPDX-License-Identifier: GPL-3.0-only
// Draws lava pools and falls. In pools the crumbs crowd towards the bank, in folds that follow it,
// and there are a few hot spots of yellow. Falling lava is drawn out as it runs downhill. UV is the
// direction the nearest fall runs in across the map, UV2.x how much this looks like it, and UV2.y how
// much a fall that lands here churns it up, see src/data/liquid_shape.h.
shader_type spatial;
render_mode cull_disabled;

#include "res://sea_map.gdshaderinc"
#include "res://ground_depth.gdshaderinc"
#include "res://lava_vents.gdshaderinc"
#include "res://lava_melt.gdshaderinc"

uniform sampler2D flow_map : filter_linear, repeat_disable; // of the pools, see liquid_flow.h
uniform bool has_flow = false;
uniform float fall_speed = 2.0; // metres a second

// The hot spots of src/data/lava_vents.h, one texel for each cell: its place, its radius, or 0 for
// none, and its chance, which times its bursts.
uniform sampler2D vent_map : filter_nearest, repeat_disable;
uniform bool has_vents = false;
uniform float vent_cell = 24.0; // metres

const float NO_VENT = -100.0;

varying vec3 world;

void vertex()
{
	world = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

// How many metres inside the nearest hot spot this is, below zero outside. They swell just before
// they burst; around is how much one lights up the melt here while it does.
float vent_at(vec2 place, vec2 ragged, out float around)
{
	ivec2 cell = ivec2(floor(vec2(place.x, -place.y) / vent_cell));
	ivec2 last = textureSize(vent_map, 0) - 1;
	float inside = NO_VENT;
	around = 0.0;
	for (int y = -1; y <= 1; y++) {
		for (int x = -1; x <= 1; x++) {
			ivec2 other = cell + ivec2(x, y);
			if (any(lessThan(other, ivec2(0))) || any(greaterThan(other, last)))
				continue;
			vec4 vent = texelFetch(vent_map, other, 0);
			if (vent.b <= 0.0)
				continue;
			vec2 burst = burst_of(vent.a, TIME);
			float swell = burst.y * smoothstep(-1.5, 0.1, burst.x)
					* (1.0 - smoothstep(BURST_LENGTH, BURST_LENGTH + 3.5, burst.x));
			float radius = vent.b * (1.0 + 0.4 * swell);
			float away = length(place + ragged - vent.rg);
			inside = max(inside, radius - away);
			around = max(around, swell * (1.0 - smoothstep(radius, radius * 3.5, away)));
		}
	}
	return inside;
}

// How fast a pool's lava moves here, in metres a second.
vec2 speed_at(vec2 place)
{
	if (!has_flow)
		return drift;
	vec2 speed = texture(flow_map, (cell_at(place) + 0.5) / vec2(textureSize(flow_map, 0))).rg;
	return speed + drift * smoothstep(0.1, 0.0, length(speed)); // pools without a fall
}

// Lava that runs down a fall, or that just will or did, drawn out along the way it runs. The
// distance along it goes on over the lip and the foot, so nothing breaks off there.
Melt falling_at(vec3 place, vec2 way, float fall, float splash)
{
	vec2 down = vec2(dot(place.xz, way) - place.y, dot(place.xz, vec2(-way.y, way.x)));
	vec2 floating = (down - vec2(fall_speed * TIME, 0.0)) / vec2(3.0, 1.0);
	return melt_at(floating, 0.0, 0.0,
			(0.35 + 0.6 * noise(floating / vec2(60.0, 40.0))) * mix(0.6, 1.0, fall) + splash * 0.45,
			NO_VENT);
}

Melt pool_at(vec3 place, float depth_here, float splash)
{
	vec2 still = place.xz;
	float bank = smoothstep(4.0, 0.3, depth_here);
	float folds = sin(depth_here * 5.0 + noise(still / 60.0) * 9.0) * bank
			* smoothstep(0.1, 0.5, depth_here);
	float hot = pool_heat(still) * (1.0 - bank * 0.6);
	hot = max(hot, 0.4 * smoothstep(0.0, 0.2, splash)) + splash * 0.65;

	vec2 speed = speed_at(still);
	float share = second_share(still);
	vec2 first_place = carried(still, speed, false);
	vec2 second_place = carried(still, speed, true);

	float vent = NO_VENT;
	if (has_vents) {
		vec2 place_shown = share < 0.5 ? first_place : second_place;
		vec2 ragged = vec2(noise(place_shown / 13.0), noise(place_shown.yx / 4.3)) - 0.5;
		float around;
		vent = vent_at(still, ragged * 2.2 + (noise(place_shown / 1.7 + 0.5) - 0.5) * 0.5, around);
		hot = max(hot, clamp(hot + around * 0.6, 0.0, 1.0));
	}
	Melt first;
	Melt second;
	if (share < 1.0)
		first = melt_at(first_place, bank, folds, hot, vent);
	if (share > 0.0)
		second = melt_at(second_place, bank, folds, hot, vent);
	if (share <= 0.0)
		return first;
	if (share >= 1.0)
		return second;
	return mix_melts(first, second, share);
}

void fragment()
{
	float steepness;
	float depth_here = depth_and_slope(world, steepness);
	float rough = noise(world.xz / 9.0 + world.y / 11.0) * 0.6 + noise(world.xz / 2.7) * 0.4;

	// A pool and the falls it joins are one body of lava: its look changes in torn patches, over
	// several metres.
	float falling = smoothstep(-0.06, 0.06,
			UV2.x - (0.08 + 0.84 * smoothstep(0.25, 0.75, rough)));
	Melt melt;
	Melt pool;
	if (falling > 0.0)
		melt = falling_at(world, normalize(UV), UV2.x, UV2.y);
	if (falling < 1.0)
		pool = pool_at(world, depth_here, UV2.y);
	if (falling <= 0.0)
		melt = pool;
	else if (falling < 1.0)
		melt = mix_melts(pool, melt, falling);

	// Along the rock it has cooled, in a ragged edge. A shallow pool on level ground is hot all over.
	float to_bank = depth_here / max(steepness, 0.15); // metres, about
	float cooled = smoothstep(0.05, -0.05, to_bank - mix(-0.1, 0.8, smoothstep(0.2, 0.8, rough)));
	float grain = noise(world.xz / 1.9 + 0.3);
	melt = mix_melts(melt, Melt(working(mix(crust_dark, crust_light, grain)),
			working(vec3(0.05, 0.003, 0.0) * (1.0 - grain)), 1.0), cooled);

	ALBEDO = melt.crust;
	EMISSION = melt.light;
	ROUGHNESS = 0.8;
	SPECULAR = 0.3 * melt.covered;
}

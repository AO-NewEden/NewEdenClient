// SPDX-License-Identifier: GPL-3.0-only
// Draws lakes, rivers and other liquids, but not lava. COLOR is the liquid's colour, and its alpha
// how hard it is to see through. UV.x is 1 for water that can be part of the open sea.
// UV2.x is 1 for clean water, 2 for the oases of deserts, 3 for their brown water, 4 for their ponds
// with scum, and 5 for swamps. It's 6 for toxic sludge, which glows day and night. UV2.y is 1 for
// liquids that lie still, and 2 if they also mirror the land around them. On a fall's sheet, UV.y is
// how many metres the water has fallen, CUSTOM0.xy the direction it runs in across the map, and
// CUSTOM0.z how many metres the sheet stands clear of the rock behind it. CUSTOM0.w is how many
// metres in from its side the place is, where the water falls free.
// CUSTOM1 is for running water: its place in river_picture, how much of what that says counts here,
// and the level that this corner was made at.
//
// Still water is calm, clear at its edge, and changes colour as it gets deeper. The biome of the
// playfield decides its looks, see lakeLook(). Slime and the like only get darker.
shader_type spatial;
render_mode cull_disabled, depth_draw_always; // or a pool would show through the fall before it

#include "res://water.gdshaderinc"
#include "res://sea_map.gdshaderinc"
#include "res://ground_depth.gdshaderinc"
#include "res://swamp.gdshaderinc"
#include "res://river.gdshaderinc"
#include "res://working_colour.gdshaderinc"

global uniform float daylight; // 1 by day, and near 0 at night
uniform bool has_sea = false;
// The white Christmas: water that lies flat is ice, with snow along its shores. Falls, and where
// they land, keep running.
uniform bool frozen = false;
uniform vec3 ice_colour : source_color = vec3(0.56, 0.76, 0.8);
uniform vec3 shore_snow : source_color = vec3(0.8, 0.83, 0.88); // as the ground's

// Still water's colours at these depths in metres, for each kind of water in UV2.x.
uniform vec4 lake_depths = vec4(1.2, 3.5, 6.5, 10.0);
uniform vec3 lake_shallow[5] : source_color;
uniform vec3 lake_middle[5] : source_color;
uniform vec3 lake_deep[5] : source_color;
uniform vec3 lake_deepest[5] : source_color;
uniform float lake_clear[5]; // metres that let about a third of the light through
uniform float lake_ripples : hint_range(0.0, 1.0) = 0.3; // of the ripples on other liquids
uniform float mirror_ripples : hint_range(0.0, 1.0) = 0.12;
uniform float mirror_strength : hint_range(0.0, 1.0) = 0.5; // 0.5 is like real water
uniform float mirror_wind : hint_range(0.0, 1.0) = 0.0; // how steep the small waves of a wind are
uniform float lake_wind : hint_range(0.0, 1.0) = 0.0; // the same, but only on clean water
uniform float own_colour : hint_range(0.0, 1.0) = 0.65; // how much of it clean water mirrors no sky
uniform float least_facing : hint_range(0.0, 0.1) = 0.08; // of clean water, see facing_normal()
uniform float river_waves : hint_range(0.0, 1.0) = 0.27; // how steep they are where it runs fast
uniform float wave_light : hint_range(0.0, 1.0) = 1.0; // how much the light on their sides shows
uniform vec3 river_colour : source_color = vec3(0.09, 0.2, 0.24);
// Falling water turns white where it stands this many metres clear of the rock: where that begins,
// and where it's complete.
uniform vec2 white_clear = vec2(1.4, 3.6);
uniform float white_speed = 6.5; // metres a second its clumps fall at

// The mats of algae that float on ponds with scum, dark where they are thin.
uniform sampler2D scum_noise : filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec3 scum_dark : source_color = vec3(0.16, 0.19, 0.08);
uniform vec3 scum_light : source_color = vec3(0.37, 0.37, 0.17);
uniform vec2 scum_cover = vec2(0.72, 0.28); // the share it covers by the shore, and where it's deep

uniform vec3 toxic_glow : source_color = vec3(0.22, 1.0, 0.08);

varying vec3 world;
varying vec3 surface;
varying vec3 tint;
varying vec2 way_down; // CUSTOM0.xy
varying float clear_of_rock; // CUSTOM0.z
varying float inside_side; // CUSTOM0.w
varying vec2 running; // metres a second

void vertex()
{
	way_down = CUSTOM0.xy;
	clear_of_rock = CUSTOM0.z;
	inside_side = CUSTOM0.w;
	running = vec2(0.0);
	if (has_rivers && CUSTOM1.z > 0.0) {
		vec4 water = river_water_at(CUSTOM1.xy);
		if (water.a >= 0.0) {
			VERTEX.y += (water.r - CUSTOM1.w) * CUSTOM1.z;
			NORMAL = normalize(mix(NORMAL, river_normal_at(CUSTOM1.xy, water.r), CUSTOM1.z));
			running = water.gb * CUSTOM1.z;
		}
	}
	world = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	surface = normalize(MODEL_NORMAL_MATRIX * NORMAL);
	tint = pow(COLOR.rgb, vec3(2.2));
}

vec3 lake_at(int look, float below)
{
	vec3 colour = mix(lake_shallow[look], lake_middle[look],
			smoothstep(lake_depths.x, lake_depths.y, below));
	colour = mix(colour, lake_deep[look], smoothstep(lake_depths.y, lake_depths.z, below));
	return mix(colour, lake_deepest[look], smoothstep(lake_depths.z, lake_depths.w, below));
}

// The colour of the scum at a place, and in its alpha how much of it covers the water. Large
// patches are torn into smaller ones, and most of them gather in the shallows. Around them, more of
// it hangs just below the surface; sunken is how much.
vec4 scum_at(vec2 place, float below, out float sunken)
{
	vec2 torn = vec2(texture(scum_noise, place / 47.0).r, texture(scum_noise, place.yx / 53.0).r);
	vec2 bent = place + (torn - 0.5) * 5.0;
	float patches = texture(scum_noise, bent / 150.0).r;
	float pieces = texture(scum_noise, bent / 45.0 + 0.3).r;
	float grain = texture(scum_noise, bent / 11.0).r;
	float height = patches * 0.5 + pieces * 0.3 + grain * 0.2;
	float cover = mix(scum_cover.x, scum_cover.y, smoothstep(0.5, 5.5, below));
	// The noise mostly lies between 0.25 and 0.75.
	float above = height - (0.75 - cover * 0.5);
	float fine = texture(scum_noise, place / 2.9).r;
	float finest = texture(scum_noise, place.yx / 0.9).r;
	float rough = (fine - 0.5) * 0.6 + (finest - 0.5) * 0.4;
	vec3 colour = mix(scum_dark, scum_light, clamp(above * 4.0 + 0.15 + rough * 1.2, 0.0, 1.0));
	sunken = smoothstep(-0.14, 0.0, above + rough * 0.08) * 0.6;
	return vec4(colour, smoothstep(-0.015, 0.02, above + rough * 0.14));
}

// How far a place in view space lies behind what is on the screen there; below zero in front of it.
float behind_screen(vec3 place, mat4 to_screen, mat4 from_screen, out vec2 uv)
{
	vec4 there = to_screen * vec4(place, 1.0);
	uv = there.xy / there.w * 0.5 + 0.5;
	vec4 shown = from_screen * vec4(uv * 2.0 - 1.0, textureLod(depth, uv, 0.0).r, 1.0);
	return shown.z / shown.w - place.z;
}

// What the water mirrors, as far as the screen shows it. Its alpha is 0 where that is only sky, and
// fades out towards the edges of the screen.
vec4 mirrored(vec3 from, vec3 towards, mat4 to_screen, mat4 from_screen)
{
	const int Steps = 48;
	const float Growth = 1.15; // the last step ends a few hundred metres away
	float near = 0.0;
	float far = 0.3;
	vec2 uv;
	for (int i = 0; i < Steps; i++) {
		vec3 place = from + towards * far;
		if (place.z > -0.1)
			break; // behind the camera
		float hidden = behind_screen(place, to_screen, from_screen, uv);
		if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))))
			break;
		// Something far in front of the place doesn't show what is there.
		if (hidden > 0.0 && hidden < 0.5 + (far - near) * 2.0) {
			for (int j = 0; j < 5; j++) {
				float middle = (near + far) * 0.5;
				if (behind_screen(from + towards * middle, to_screen, from_screen, uv) > 0.0)
					far = middle;
				else
					near = middle;
			}
			behind_screen(from + towards * far, to_screen, from_screen, uv);
			vec2 inside = smoothstep(vec2(0.0), vec2(0.08), uv)
					* smoothstep(vec2(0.0), vec2(0.08), 1.0 - uv);
			return vec4(textureLod(screen, uv, 0.0).rgb, inside.x * inside.y);
		}
		near = far;
		far *= Growth;
	}
	return vec4(0.0);
}

float noise(vec2 place)
{
	return texture(scum_noise, place).r;
}

// How far a place is from the nearest border between random cells about size metres across,
// in metres: where ice cracks, the cracks run long and nearly straight between such borders.
float crack_distance(vec2 place, float size, int seed)
{
	vec2 at = place / size;
	ivec2 cell = ivec2(floor(at));
	vec2 inside = fract(at);
	vec2 nearest = vec2(0.0);
	float best = 8.0;
	for (int y = -1; y <= 1; y++) {
		for (int x = -1; x <= 1; x++) {
			ivec2 other = cell + ivec2(x, y);
			vec2 point = vec2(ivec2(x, y)) + cell_chances(other * 3 + seed).xy - inside;
			float d = dot(point, point);
			if (d < best) {
				best = d;
				nearest = point;
			}
		}
	}
	float border = 8.0;
	for (int y = -2; y <= 2; y++) {
		for (int x = -2; x <= 2; x++) {
			ivec2 other = cell + ivec2(x, y);
			vec2 point = vec2(ivec2(x, y)) + cell_chances(other * 3 + seed).xy - inside;
			vec2 between = point - nearest;
			if (dot(between, between) > 0.0001)
				border = min(border, dot(0.5 * (nearest + point), normalize(between)));
		}
	}
	return border * size;
}

// How brightly toxic sludge glows at a place. Slow swirls push it around, with bright threads where
// they meet.
float toxic_light(vec2 place)
{
	vec2 swirl = vec2(noise(place / 270.0 + TIME * 0.0011), noise(place.yx / 230.0 - TIME * 0.0009));
	vec2 bent = place + (swirl - 0.5) * 55.0;
	float clouds = noise(bent / 410.0 - TIME * 0.0008);
	float thread = 1.0 - smoothstep(0.0, 0.09, abs(noise(bent / 290.0 + TIME * 0.001) - 0.5));
	float grain = noise(bent / 60.0);
	return 0.2 + 0.3 * smoothstep(0.25, 0.75, clouds)
			+ 0.3 * thread * thread * smoothstep(0.2, 0.7, grain);
}

// As noise(), without its finest bumps, so that what is made of it has rounded edges.
float soft_noise(vec2 place)
{
	vec2 pixel = fwidth(place) * vec2(textureSize(scum_noise, 0));
	return textureLod(scum_noise, place, max(2.0, log2(max(pixel.x, pixel.y)))).r;
}

// The clumps that falling water breaks up into, from 0 between them to 1 in their middles, at a
// place that is x metres across the fall and y metres down it. Rounded heads over a metre wide and
// twice as long, with smaller ones among them that fall faster. Their paths sway from side to side,
// so nothing in it is a straight line. The noise repeats every 1, with bumps about an eighth of
// that apart.
float falling_clumps(vec2 at)
{
	float down = at.y - white_speed * TIME;
	float sway = (soft_noise(vec2(at.x / 31.0, down / 43.0)) - 0.5) * 4.0
			+ (soft_noise(vec2(at.x / 13.0 + 0.61, down / 23.0)) - 0.5) * 1.5;
	float large = soft_noise(vec2((at.x + sway) / 12.0, down / 25.0));
	float small = soft_noise(vec2((at.x - sway * 0.6) / 5.3 + 0.37,
			(down - 0.3 * white_speed * TIME) / 10.5));
	return smoothstep(0.25, 0.75, large * 0.7 + small * 0.3);
}

void fragment()
{
	if (has_sea && UV.x > 0.5 && is_sea(world.xz))
		discard; // sea.gdshader draws it

	float eye_distance = length(VERTEX);
	bool toxic = UV2.x > 5.5;
	bool lake = UV2.x > 0.5 && !toxic && UV2.y > 0.5;
	int look = clamp(int(UV2.x - 0.5), 0, 4);
	bool swamp = lake && look == 4;
	bool mirrors = lake && UV2.y > 1.5;
	// How much of it is ice: water that lies flat, not that of a fall.
	float ice = frozen && UV2.x > 0.5 && !toxic
			? smoothstep(0.88, 0.97, surface.y) * (1.0 - smoothstep(0.0, 0.2, UV.y)) : 0.0;
	// Where on the water's own pattern it is. A fall's sheet (FallWater) carries in UV.y how far it
	// has fallen below the river's level: going down its face moves on along the way it runs, as
	// going along the river does, so that it looks the same from the side as from above. Where it
	// hasn't fallen, that is the place across the map, as the river's surface has it.
	vec2 fall_way = dot(way_down, way_down) > 0.01 ? normalize(way_down) : vec2(0.0);
	float fallen_by = max(UV.y, 0.0);
	vec2 place = world.xz + fall_way * fallen_by;
	vec2 tilt = ripple_tilt(place, eye_distance);
	if (lake)
		tilt *= mirrors ? mirror_ripples : lake_ripples;
	float wind = look == 0 ? max(mirror_wind, lake_wind) : mirror_wind;
	if (mirrors && wind > 0.0) {
		// Short waves with long crests, stronger where a gust touches the water.
		vec2 waves = ripple(place / vec2(9.0, 3.6) + TIME * vec2(0.01, 0.07))
				+ ripple(place / vec2(4.1, 1.9) + TIME * vec2(-0.02, 0.11)) * 0.7;
		float gust = 0.7 + 0.6 * ripple(place / 160.0 + TIME * 0.003).x;
		tilt += waves * vec2(0.5, 1.0) * wind * max(gust, 0.2)
				/ (1.0 + eye_distance / 90.0);
	}
	River river = River(vec2(0.0));
	float runs = 0.0; // from 0 in a lake to 1 where a river is fast
	// Down a fall's face it runs as fast as water falls from the river's level.
	vec2 current = running + fall_way * sqrt(2.0 * 9.81 * fallen_by);
	if (lake && look == 0) {
		runs = smoothstep(0.05, 0.9, length(current));
		if (runs > 0.0) {
			river = river_at(place, current);
			tilt += river.tilt * river_waves * runs / (1.0 + eye_distance / 150.0);
		}
	}
	// Its waves also show by the light on their sides, where the water mirrors little.
	float glint = 1.0 + clamp((river.tilt.x + river.tilt.y) * 0.9 * wave_light, -0.75, 1.8) * runs;
	vec4 weed = vec4(0.0);
	if (swamp) {
		float pixel = max(length(dFdx(world.xz)), length(dFdy(world.xz)));
		float below = depth_below(world);
		weed = duckweed_at(world.xz, below, pixel);
		vec4 pads = lily_pads_at(world, pixel);
		weed = vec4(mix(weed.rgb, pads.rgb, pads.a), max(weed.a, pads.a));
		weed.a *= 1.0 - smoothstep(0.0, 0.3, length(current)); // running water washes it away
		// It holds small waves down, but the rings of bubbles rock it a little.
		tilt = tilt * (1.0 - weed.a) + bubble_rings(world.xz, below) * mix(1.0, 0.3, weed.a);
	}
	tilt *= 1.0 - ice;
	// The tilt is along the surface, which way its pattern runs on it (a cotangent frame, from how
	// both change across the screen): across the map on level water, down the face on a fall.
	vec3 normal;
	{
		vec3 dp1 = dFdx(world);
		vec3 dp2 = dFdy(world);
		vec2 duv1 = dFdx(place);
		vec2 duv2 = dFdy(place);
		vec3 dp2perp = cross(dp2, surface);
		vec3 dp1perp = cross(surface, dp1);
		vec3 along_u = dp2perp * duv1.x + dp1perp * duv2.x;
		vec3 along_v = dp2perp * duv1.y + dp1perp * duv2.y;
		float scale = inversesqrt(max(max(dot(along_u, along_u), dot(along_v, along_v)), 1e-12));
		normal = normalize(surface + (along_u * tilt.x + along_v * tilt.y) * scale);
	}
	NORMAL = facing_normal(normal, VIEW, VIEW_MATRIX, look == 0 ? least_facing : 0.08);

	// The water is a volume, from its surface to the ground below or behind it: how far the eye
	// looks through it is the way from the surface to what lies behind it there, on a lake as on
	// a fall's face.
	float thickness = max(thickness_at(SCREEN_UV, INV_PROJECTION_MATRIX, eye_distance), 0.0);
	vec3 clear;
	vec3 behind = see_through(lake ? vec4(COLOR.rgb, 0.0) : COLOR, SCREEN_UV, tilt,
			INV_PROJECTION_MATRIX, eye_distance, thickness, clear);
	// Mixed as sRGB with the liquid's own colours, which are written that way; all of it goes into
	// the working space at the end.
	behind = from_working(behind);

	if (lake) {
		// Things in the water, such as reeds, are nearer to the surface than the ground.
		float below = depth_below(world);
		// A fall's face is as deep as the water the eye looks through there, not as the ground
		// lies below it.
		below = mix(below, thickness, smoothstep(0.0, 1.5, fallen_by));
		// How much water the eye looks through: all of its way through the volume.
		float seen = thickness;
		float through = exp(-seen / lake_clear[look]);
		vec3 deep = lake_at(look, below);
		// The current stirs up lighter water.
		deep = mix(deep, river_colour, runs * 0.12);
		ALBEDO = deep * glint * (1.0 - through);
		EMISSION = behind * mix(lake_shallow[look], vec3(1.0), 0.6) * through;
	} else {
		float darker = UV2.y > 0.5
				? mix(1.2, 0.5, smoothstep(0.0, 6.0, depth_below(world))) : 1.0;
		ALBEDO = tint * darker * (1.0 - clear);
		EMISSION = behind;
		if (toxic) {
			ALBEDO *= 0.6;
			EMISSION += toxic_glow * toxic_light(world.xz) * (1.0 - clear);
		}
	}
	ROUGHNESS = 0.08;
	SPECULAR = lake ? 0.12 : 0.25; // a lake's own colour shows more than the sky's
	if (mirrors) {
		SPECULAR = swamp ? 0.3 : mirror_strength; // it even mirrors the sky darkly
		RADIANCE = mirrored(VERTEX, reflect(-VIEW, NORMAL), PROJECTION_MATRIX,
				INV_PROJECTION_MATRIX);
		RADIANCE.rgb = from_working(RADIANCE.rgb);
		// A desert's big lake keeps its own colour far away, where it would mirror little but the sky.
		if (look == 0 && own_colour > 0.0)
			RADIANCE = vec4(mix(lake_middle[0] * 1.5 * daylight * glint, RADIANCE.rgb, RADIANCE.a),
					mix(clamp(own_colour * (1.45 - 0.45 * glint), 0.2, 0.95) * daylight, 1.0, RADIANCE.a)); // at night only the sky is left to see
		// Falling water is no still mirror: down a fall's face it stops mirroring what lies around
		// it, sharp, and mirrors the sky all over it as a rough surface does, which is the blue
		// the river has seen from above.
		float falling = smoothstep(0.0, 1.5, fallen_by);
		RADIANCE.a *= 1.0 - falling;
		ROUGHNESS = mix(ROUGHNESS, 0.4, falling);
	}
	if (lake && look == 3) {
		float sunken;
		vec4 scum = scum_at(world.xz, depth_below(world), sunken);
		ALBEDO = mix(mix(ALBEDO, scum_dark * 0.7, sunken), scum.rgb, scum.a);
		EMISSION *= (1.0 - sunken) * (1.0 - scum.a);
		ROUGHNESS = mix(ROUGHNESS, 0.85, scum.a);
		SPECULAR *= 1.0 - scum.a * 0.8;
	}
	if (swamp) {
		ALBEDO = mix(ALBEDO, weed.rgb, weed.a);
		EMISSION *= 1.0 - weed.a;
		ROUGHNESS = mix(ROUGHNESS, 0.6, weed.a);
		SPECULAR *= 1.0 - smoothstep(0.0, 0.4, weed.a) * 0.75; // no glint around every leaf
	}
	float snowy = 0.0;
	if (ice > 0.0) {
		// Clear ice over the water's own colours, cloudier where it's deep, with white cracks
		// that run a long way and the trapped bubbles of the first freeze.
		float pixel = max(length(dFdx(world.xz)), length(dFdy(world.xz)));
		float below = depth_below(world);
		// Bent a little, gently enough never to fold over (the noise's bumps are about 8 m apart).
		vec2 bent = world.xz + (vec2(noise(world.xz / 61.0), noise(world.zx / 57.0)) - 0.5) * 2.5;
		// Long cracks with a halo of white where the ice around them shattered, and finer ones
		// between them; only some of the borders crack. Each is at least a pixel wide, and they
		// fade out where they would be much finer than that.
		float long_crack = crack_distance(bent, 24.0, 5);
		float short_crack = crack_distance(bent + 7.3, 7.0, 11);
		float cracks = ((1.0 - smoothstep(0.025, 0.025 + pixel * 1.5, long_crack))
						+ (1.0 - smoothstep(0.0, 0.5, long_crack)) * 0.25)
						* smoothstep(0.42, 0.55, noise(bent / 140.0))
				+ ((1.0 - smoothstep(0.012, 0.012 + pixel * 1.5, short_crack))
						+ (1.0 - smoothstep(0.0, 0.2, short_crack)) * 0.15)
						* 0.6 * smoothstep(0.5, 0.62, noise(bent / 60.0 + 0.5));
		cracks *= 1.0 - smoothstep(0.08, 0.4, pixel); // too fine far away
		float bubbles = smoothstep(0.74, 0.8, noise(world.xz / 0.7)) * smoothstep(0.62, 0.72, noise(world.xz / 30.0));
		vec3 under = lake ? lake_at(look, below) : tint;
		vec3 frozen_look = mix(ice_colour * mix(1.0, 0.55, smoothstep(0.5, 6.0, below)), under, 0.3);
		frozen_look = mix(frozen_look, vec3(0.88, 0.93, 0.96), clamp(cracks, 0.0, 1.0) * 0.8 + bubbles * 0.35);
		// Snow lies thick at the shore and thins out over the first few metres, in drifts, with
		// patches blown farther out.
		float drift = (noise(world.xz / 40.0) - 0.5) + (noise(world.xz / 11.0) - 0.5) * 0.4;
		// How far the shore is: the depth over how steeply the bed falls away there.
		vec2 bed = vec2(depth_below(world + vec3(1.5, 0.0, 0.0)) - depth_below(world - vec3(1.5, 0.0, 0.0)),
				depth_below(world + vec3(0.0, 0.0, 1.5)) - depth_below(world - vec3(0.0, 0.0, 1.5))) / 3.0;
		float to_shore = below / max(length(bed), 0.03);
		float edge = 1.0 - smoothstep(0.3, 4.0, to_shore + drift * 3.0);
		// Farther out, only a thin frost in wide, soft clouds.
		float frost = noise(world.xz / 160.0) * 0.7 + noise(world.zx / 45.0) * 0.3;
		float patches = smoothstep(0.45, 0.8, frost) * 0.35;
		snowy = clamp(max(edge, patches), 0.0, 1.0) * ice;
		vec3 snow = shore_snow * (0.94 + 0.08 * noise(world.xz / 0.9));
		ALBEDO = mix(ALBEDO, mix(frozen_look, snow, snowy / max(ice, 0.001)), ice);
		EMISSION *= 1.0 - ice * 0.75; // the ice hides most of what is under it
		ROUGHNESS = mix(ROUGHNESS, mix(0.12, 0.8, snowy), ice);
		SPECULAR = mix(SPECULAR, mix(0.35, 0.4, snowy), ice);
		if (mirrors)
			RADIANCE.a *= 1.0 - snowy;
	}
	ALPHA = smoothstep(0.0, 0.15, thickness); // metres, so that there is no hard line along the shore
	ALPHA = mix(ALPHA, smoothstep(0.0, 0.03, thickness), ice); // ice is solid right up to the shore
	// Water that falls free of the rock breaks up into white clumps. Water that runs down the rock
	// keeps the river's look.
	float free = toxic ? 0.0 : smoothstep(white_clear.x, white_clear.y, clear_of_rock);
	if (free > 0.0) {
		// Across the fall on its face, and along its way on its sides, which face across it.
		vec2 across_way = vec2(-fall_way.y, fall_way.x);
		float across = dot(world.xz, mix(across_way, fall_way,
				smoothstep(0.6, 0.9, abs(dot(surface.xz, across_way)))));
		vec2 at = vec2(across, fallen_by);
		float clumps = falling_clumps(at);
		// Fine spray, which roughens their edges and falls along with them.
		float spray = noise(vec2(at.x / 3.1, (at.y - white_speed * 1.15 * TIME) / 4.7));
		float torn = clumps + (spray - 0.5) * 0.7;
		// The middles of the clumps turn white first, then all of it, thinner between them, so
		// that the white has no edge of its own along the lip.
		float least = mix(1.1, -0.25, free);
		float white = smoothstep(least, least + 0.6, torn);
		// The clumps stand out of the sheet by a hand's width or two.
		vec2 beside = vec2(0.15, 0.3);
		vec2 steep = 0.25 * white * vec2(falling_clumps(at + vec2(beside.x, 0.0)) - clumps,
				falling_clumps(at + vec2(0.0, beside.y)) - clumps) / beside;
		vec3 across_face = normalize(cross(vec3(0.0, 1.0, 0.0), surface) + vec3(1e-5, 0.0, 0.0));
		across_face *= dot(across_face.xz, across_way) < 0.0 ? -1.0 : 1.0;
		vec3 down_face = cross(across_face, surface);
		down_face *= down_face.y > 0.0 ? -1.0 : 1.0;
		vec3 lumpy = normalize(surface - across_face * steep.x - down_face * steep.y);
		NORMAL = normalize(mix(NORMAL, facing_normal(lumpy, VIEW, VIEW_MATRIX, 0.08), white));
		float lit = smoothstep(-0.1, 1.1, torn);
		ALBEDO = mix(ALBEDO, mix(vec3(0.42, 0.53, 0.62), vec3(0.95), lit), white);
		// Water full of air passes the daylight on through it: it's bright in the shade too.
		EMISSION = mix(EMISSION, vec3(0.85, 0.92, 1.0) * mix(0.06, 0.22, lit) * daylight, white);
		ROUGHNESS = mix(ROUGHNESS, 0.9, white);
		SPECULAR *= 1.0 - white * 0.8;
		// It breaks apart as it falls: the farther down, the more of the thin water between the
		// clumps opens, and what is behind the fall shows through the gaps.
		float apart = mix(-0.6, 0.25, smoothstep(2.0, 14.0, fallen_by) * free);
		ALPHA = max(ALPHA, white) * smoothstep(apart - 0.25, apart + 0.1, torn);
	}
	// Its sides fray into clumps too, where it falls free. Nothing is left of the strip in which the
	// sheet folds back to the rock beside it.
	float side = toxic ? 0.0 : (1.0 - smoothstep(0.7, 2.0, inside_side))
			* step(0.01, dot(way_down, way_down));
	vec2 sideways = vec2(-fall_way.y, fall_way.x);
	side = max(side, free * smoothstep(0.75, 0.95, abs(dot(surface.xz, sideways))));
	if (side > 0.0) {
		float across = dot(world.xz, sideways);
		ALPHA *= smoothstep(side * 1.4 - 0.35, side * 1.4, falling_clumps(vec2(across, fallen_by)));
	}
	// What isn't there can't hide anything, nor can the thin edges of white clumps: the mist behind
	// them would be missing along a dark line.
	if (ALPHA < mix(0.02, 0.4, max(free, side)))
		discard;
	ALBEDO = working(ALBEDO);
	EMISSION = working(EMISSION);
	if (mirrors)
		RADIANCE.rgb = working(RADIANCE.rgb);
}

// SPDX-License-Identifier: GPL-3.0-only
// Draws lakes, rivers and other liquids, but not lava. COLOR is the liquid's colour, and its alpha
// how hard it is to see through. UV.x is 1 for water that can be part of the open sea.
// UV2.x is 1 for clean water, 2 for the oases of deserts, 3 for their brown water, 4 for their ponds
// with scum, and 5 for swamps. It's 6 for toxic sludge, which glows day and night. UV2.y is 1 for
// liquids that lie still, and 2 if they also mirror the land around them. CUSTOM0.xy is the direction the
// nearest fall runs in across the map, CUSTOM0.z how much this looks like it, and CUSTOM0.w how much
// a fall that lands here churns it up, see src/data/liquid_shape.h.
//
// Still water is calm, clear at its edge, and changes colour as it gets deeper. The biome of the
// playfield decides its looks, see lakeLook(). Slime and the like only get darker. Falling water
// thins out over the lip, and breaks up into white veils with the wet rock between them.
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

// The mats of algae that float on ponds with scum, dark where they are thin.
uniform sampler2D scum_noise : filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec3 scum_dark : source_color = vec3(0.16, 0.19, 0.08);
uniform vec3 scum_light : source_color = vec3(0.37, 0.37, 0.17);
uniform vec2 scum_cover = vec2(0.72, 0.28); // the share it covers by the shore, and where it's deep

uniform vec3 toxic_glow : source_color = vec3(0.22, 1.0, 0.08);

uniform vec3 foam_colour: source_color = vec3(1.0, 0.98, 0.94); // the sky makes it bluer
uniform float fall_speed = 6.5; // metres a second, about as fast as the slowest veils fall

varying vec3 world;
varying vec3 surface;
varying vec3 tint;
varying vec4 near_fall; // CUSTOM0

void vertex()
{
	near_fall = CUSTOM0;
	// Water bulges where it runs over the lip, more in some places than in others, or its crest would
	// be a straight line. It fades out towards the pool and down the fall. The foot has none.
	float lip = smoothstep(0.0, 0.25, near_fall.z) * (1.0 - smoothstep(0.35, 0.95, near_fall.z))
			* (1.0 - smoothstep(0.0, 0.1, near_fall.w));
	if (lip > 0.0) {
		float across = dot(VERTEX.xz, vec2(-near_fall.y, near_fall.x)) / max(length(near_fall.xy), 0.01);
		float bulge = 0.5 + 0.2 * sin(across * 0.9 + TIME * 0.3) + 0.17 * sin(across * 2.1 - TIME * 0.7)
				+ 0.13 * sin(across * 3.7 + TIME * 1.1);
		VERTEX.y += lip * bulge * 0.55;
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

// Falling water breaks up into veils that hang down in a V: bright at the tip, which falls ahead, and
// thinning out in the trail above it. This is how bright those of one size are at a place, across the
// fall and down it. Size is how wide and how long they are, in metres, and pixel how many one covers.
float veils_at(vec2 down, vec2 size, float speed, int seed, float pixel)
{
	float dark = 1.0;
	int column = int(floor(down.x / size.x));
	for (int i = -1; i <= 1; i++) {
		vec4 own = cell_chances(ivec2(column + i, seed));
		float fallen = (down.y - speed * mix(0.85, 1.2, own.x) * TIME) / size.y + own.y * 9.0;
		vec4 chances = cell_chances(ivec2((column + i) * 7 + seed, int(floor(fallen))));
		float middle = (float(column + i) + 0.5 + (chances.x - 0.5) * 0.8) * size.x;
		float aside = abs(down.x - middle) / size.x / mix(0.7, 1.1, chances.y);
		// How far above the V's edge, in its length.
		float above = 1.0 - fract(fallen) - aside * 0.55;
		float soft = 0.2 + pixel / size.y;
		float veil = smoothstep(0.0, soft, above) * exp(-above * 2.4)
				* smoothstep(1.0, 0.75, above + aside * 0.55) * smoothstep(1.35, 0.6, aside);
		dark *= 1.0 - veil * mix(0.5, 1.0, chances.z);
	}
	return 1.0 - dark;
}

// How much of a place on a fall is white water. The distance down goes on over the lip and the foot,
// so nothing breaks off there. Fallen is how much of the pool's look is gone, and bright is how
// bright the white is.
float white_water(vec3 place, vec2 way, float fall, out float fallen, out float bright)
{
	vec2 down = vec2(dot(place.xz, vec2(-way.y, way.x)), dot(place.xz, way) - place.y);
	float pixel = max(length(dFdx(place)), length(dFdy(place)));
	// Nothing in it is quite straight, or of the same width everywhere.
	float sway = noise(vec2(down.x / 23.0, (down.y - fall_speed * 0.7 * TIME) / 75.0)) - 0.5;
	float torn = noise(vec2(down.x / 6.0, (down.y - fall_speed * 1.1 * TIME) / 38.0)) - 0.5;
	float threads = noise(vec2((down.x + sway * 0.5) / 3.1, (down.y - fall_speed * 1.3 * TIME) / 60.0)) - 0.5;
	vec2 bent = down + vec2(sway * 0.6 + torn * 0.12, torn * 2.0 + threads * 0.8);
	float veils = veils_at(bent, vec2(3.1, 12.0), fall_speed * 1.15, 3, pixel) * 0.95;
	veils += veils_at(bent + 5.3, vec2(1.15, 8.0), fall_speed * 1.4, 17, pixel) * 0.5;
	veils += veils_at(bent + 9.1, vec2(0.55, 4.5), fall_speed * 1.25, 41, pixel) * 0.3;
	veils *= 1.0 + threads * 0.6;
	// The haze between them, thinner where ribs in the rock split the water.
	float ribs = smoothstep(0.5, 0.75, noise(vec2(down.x / 26.0 + 0.4, down.y / 160.0)));
	float haze = 0.4 + sway * 0.5 + threads * 0.35 - ribs * 0.3;
	// At the lip, white tongues begin at different points.
	fallen = smoothstep(0.3, 0.8, fall + sway * 0.3 + threads * 0.35 * (1.0 - fall));
	bright = clamp(0.3 + veils * 0.75 + threads * 0.35, 0.0, 1.0);
	// Only on the fall itself: beyond its foot, the pool's current takes over.
	return clamp(haze + veils * 0.75, 0.0, 1.0) * smoothstep(0.15, 0.85, fallen + veils * 0.25)
			* smoothstep(0.05, 0.4, fall);
}

// How much of a pool foam covers where a fall lands. The current carries it away from there, and it
// thins out. It starts anew every few seconds, as the pattern of a river does, see river_at().
float foam_at(vec2 place, vec2 current, float splash)
{
	const float turn = 3.5; // seconds
	float height = 0.0;
	float all = 0.0;
	for (int i = 0; i < 2; i++) {
		float phase = fract(TIME / turn + float(i) * 0.5);
		float share = 1.0 - abs(phase * 2.0 - 1.0);
		vec2 moved = place - current * (phase - 0.5) * turn + float(i) * 31.3;
		float patches = noise(moved / 17.0);
		float torn = noise(moved / 6.1 + patches * 0.3);
		float bubbles = noise(moved.yx / 1.7);
		height += (patches * 0.4 + torn * 0.4 + bubbles * 0.2 - 0.5) * share;
		all += share * share;
	}
	height = 0.5 + height / sqrt(all);
	return smoothstep(0.34, 0.8, height + splash * 0.8 - 0.36) * smoothstep(0.0, 0.25, splash);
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
	// How much of it is ice: water that lies flat, away from where a fall runs or lands.
	float ice = frozen && UV2.x > 0.5 && !toxic
			? smoothstep(0.88, 0.97, surface.y) * (1.0 - smoothstep(0.0, 0.2, near_fall.z))
					* (1.0 - smoothstep(0.02, 0.3, near_fall.w))
			: 0.0;
	// Where on the water's own pattern it is. A fall's sheet (FallWater) carries in UV.y how far it
	// has fallen below the river's level: going down its face moves on along the way it runs, as
	// going along the river does, so that it looks the same from the side as from above. Where it
	// hasn't fallen, that is the place across the map, as the river's planes have it.
	vec2 fall_way = dot(near_fall.xy, near_fall.xy) > 0.01 ? normalize(near_fall.xy) : vec2(0.0);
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
	// A fall pushes the water on where it lands, and that turns into the pool's own current.
	vec2 current = river_speed_at(world.xz);
	if (dot(near_fall.xy, near_fall.xy) > 0.01)
		current += normalize(near_fall.xy) * 1.4 * near_fall.w;
	// Down a fall's face it runs as fast as water falls from the river's level.
	current += fall_way * sqrt(2.0 * 9.81 * fallen_by);
	if (lake && look == 0) {
		runs = smoothstep(0.05, 0.9, length(current));
		if (runs > 0.0) {
			river = river_at(place, current);
			// The falls have their own look, so the waves are small there.
			float steep = mix(river_waves, 0.22, smoothstep(0.1, 0.5, near_fall.z));
			tilt += river.tilt * steep * runs / (1.0 + eye_distance / 150.0);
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
		weed.a *= 1.0 - smoothstep(0.0, 0.3, near_fall.z + near_fall.w); // falls wash it away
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
	if (near_fall.z > 0.0) {
		// Falls are seen from the front also where they are higher than the camera.
		vec3 turned = (VIEW_MATRIX * vec4(normal, 0.0)).xyz;
		float front = dot((VIEW_MATRIX * vec4(surface, 0.0)).xyz, VIEW) < 0.0 ? -1.0 : 1.0;
		NORMAL = normalize(turned * front + VIEW * max(0.08 - dot(turned * front, VIEW), 0.0));
	} else {
		NORMAL = facing_normal(normal, VIEW, VIEW_MATRIX, look == 0 ? least_facing : 0.08);
	}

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
	float shore = 0.15; // metres, so that there is no hard line along it
	if (dot(near_fall.xy, near_fall.xy) > 0.01 && near_fall.z + near_fall.w > 0.0) {
		vec2 way = normalize(near_fall.xy);
		float fallen;
		float bright;
		float white = white_water(world, way, near_fall.z, fallen, bright);
		white = max(white, foam_at(world.xz, current, near_fall.w));
		// It runs fast over the lip, which clouds it. Between the veils farther down there is only
		// a thin film, which makes the rock dark.
		float cloudy = smoothstep(0.0, 0.35, near_fall.z);
		vec3 water = lake ? lake_middle[look] : tint;
		ALBEDO = mix(ALBEDO, water, cloudy * 0.85);
		ALBEDO = mix(ALBEDO * (1.0 - fallen * 0.4), foam_colour * mix(0.62, 1.0, bright), white);
		EMISSION *= mix(1.0, 0.15, cloudy) * (1.0 - white);
		ROUGHNESS = mix(mix(ROUGHNESS, 0.25, fallen), 0.8, white);
		SPECULAR *= (1.0 - white * 0.8) * (1.0 - fallen * 0.6);
		// Its sides fray where it runs over the rock, drawn out along the fall.
		vec2 down = vec2(dot(world.xz, vec2(-way.y, way.x)), dot(world.xz, way) - world.y);
		float frayed = noise(vec2(down.x / 9.0, (down.y - fall_speed * TIME) / 55.0));
		float film = depth_below(world) * surface.y - max(frayed - 0.35, 0.0) * 0.25;
		shore = mix(shore, 0.04, fallen);
		ALPHA = smoothstep(0.0, shore, thickness) * mix(1.0, smoothstep(0.0, 0.3, film), cloudy);
	} else {
		ALPHA = smoothstep(0.0, shore, thickness);
	}
	ALPHA = mix(ALPHA, smoothstep(0.0, 0.03, thickness), ice); // ice is solid right up to the shore
	if (ALPHA < 0.02)
		discard; // what isn't there can't hide anything
	ALBEDO = working(ALBEDO);
	EMISSION = working(EMISSION);
	if (mirrors)
		RADIANCE.rgb = working(RADIANCE.rgb);
}

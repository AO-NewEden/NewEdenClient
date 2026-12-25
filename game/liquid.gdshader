// SPDX-License-Identifier: GPL-3.0-only
// Draws lakes, rivers and other liquids, but not lava. COLOR is the liquid's colour, and its alpha
// how hard it is to see through. UV.x is 1 for water that can be part of the open sea.
// UV2.x is 1 for clean water, 2 for the oases of deserts, 3 for their brown water, 4 for their ponds
// with scum, and 5 for swamps. It's 6 for toxic sludge, which glows day and night. UV2.y is 1 for
// liquids that lie still, and 2 if they also mirror the land around them. On a fall's sheet, UV.y is
// how many metres the water has fallen, CUSTOM0.xy the direction it runs in across the map, and
// CUSTOM0.z how many metres the sheet stands clear of the rock behind it. CUSTOM0.w is how many
// metres in from its side the place is, where its front and its back meet.
// CUSTOM2.xy is where on the fall's surface the place is, in metres along that surface: around it, and
// down it, going on from where the river's surface is across the map.
// CUSTOM1 is for running water: its place in river_picture, how much of what that says counts here,
// from 0 to 1, on top of twice how often its cells are doubled from river_cell, and the level that
// this corner was made at.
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
uniform vec3 foam_colour : source_color = vec3(0.82, 0.86, 0.88);
// What the water carries: how much of a fall's face shows the water's own colour and not the sky's.
uniform float murky : hint_range(0.0, 1.0) = 0.0;
// How much foam begins to show, and how much more than that covers half of the water. No amount covers
// all of it, so that the foam of a fall opens up little by little as it drifts away.
uniform vec2 foam_shows = vec2(0.08, 0.2);
// How much gathers right at what stands in water that runs a metre a second. It goes by the square of
// the speed, up to twice as much.
uniform float foam_gathers = 0.6;
// Falling water turns white where it stands this many metres clear of the rock: where that begins,
// and where it's complete.
uniform vec2 white_clear = vec2(1.4, 3.6);
uniform float white_speed = 6.5; // metres a second its clumps fall at
uniform float clump_height = 0.9; // metres from between the clumps to the middles of them

// The mats of algae that float on ponds with scum, dark where they are thin.
uniform sampler2D scum_noise : filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec3 scum_dark : source_color = vec3(0.16, 0.19, 0.08);
uniform vec3 scum_light : source_color = vec3(0.37, 0.37, 0.17);
uniform vec2 scum_cover = vec2(0.72, 0.28); // the share it covers by the shore, and where it's deep

uniform vec3 toxic_glow : source_color = vec3(0.22, 1.0, 0.08);

varying vec3 world;
varying vec3 corner_normal;
varying vec3 tint;
varying vec2 way_down; // CUSTOM0.xy
varying float clear_of_rock; // CUSTOM0.z
varying float inside_side; // CUSTOM0.w
varying vec2 on_surface; // CUSTOM2.xy
varying vec2 running; // metres a second
varying float foam; // as river_picture has it, see foam_shows
// Its place in river_picture, metres between two of that river's texels, and 1; 0 where it has none.
varying vec4 on_river;

// As noise(), without its finest bumps, so that what is made of it has rounded edges. Pixel is how
// much of the place one of the screen covers.
float soft_noise(vec2 place, vec2 pixel)
{
	pixel *= vec2(textureSize(scum_noise, 0));
	return textureLod(scum_noise, place, max(2.0, log2(max(max(pixel.x, pixel.y), 1e-6)))).r;
}

// The clumps that falling water breaks up into, from 0 between them to 1 in their middles, at a
// place that is x metres across the fall and y metres down it; pixel is how many metres of that one
// of the screen covers. Rounded heads over a metre wide and twice as long, with smaller ones among
// them that fall faster. Their paths sway from side to side, so nothing in it is a straight line.
// The noise repeats every 1, with bumps about an eighth of that apart.
float falling_clumps(vec2 at, vec2 pixel)
{
	float down = at.y - white_speed * TIME;
	float sway = (soft_noise(vec2(at.x / 31.0, down / 43.0), pixel / vec2(31.0, 43.0)) - 0.5) * 4.0
			+ (soft_noise(vec2(at.x / 13.0 + 0.61, down / 23.0), pixel / vec2(13.0, 23.0)) - 0.5) * 1.5;
	float large = soft_noise(vec2((at.x + sway) / 12.0, down / 25.0), pixel / vec2(12.0, 25.0));
	float small = soft_noise(vec2((at.x - sway * 0.6) / 5.3 + 0.37,
			(down - 0.3 * white_speed * TIME) / 10.5), pixel / vec2(5.3, 10.5));
	return smoothstep(0.25, 0.75, large * 0.7 + small * 0.3);
}

// How much of falling water has broken up: none at the lip, and more the farther it has fallen
// free of the rock.
float broken_up(float clear, float fallen)
{
	return smoothstep(white_clear.x, white_clear.y, clear) * smoothstep(0.3, 5.0, fallen);
}

void vertex()
{
	way_down = CUSTOM0.xy;
	clear_of_rock = CUSTOM0.z;
	inside_side = CUSTOM0.w;
	on_surface = CUSTOM2.xy;
	running = vec2(0.0);
	foam = 0.0;
	on_river = vec4(0.0);
	if (has_rivers && CUSTOM1.z > 0.0) {
		vec4 water = river_water_at(CUSTOM1.xy);
		if (water.a >= 0.0) {
			float doubled = floor(CUSTOM1.z * 0.5);
			float counts = CUSTOM1.z - 2.0 * doubled;
			vec3 up = river_normal_at(CUSTOM1.xy, water.r, river_cell * exp2(doubled));
			// What stands so far from it is another water, such as a film that runs down the cliff
			// beside a pool: it doesn't pull this one up there.
			// A fall's sheet only goes along less far, or there would be a groove in it.
			bool sheet = dot(way_down, way_down) > 0.01;
			float higher = water.r - CUSTOM1.w;
			float same = sheet ? counts : counts * (1.0 - smoothstep(1.0, 2.0, abs(higher)));
			VERTEX.y += clamp(higher, -1.0, 1.0) * same;
			NORMAL = normalize(mix(NORMAL, up, same));
			// A fall takes the river's speed and its foam along, all the way down.
			float along = dot(way_down, way_down) > 0.01 ? 1.0 : counts;
			running = water.gb * along;
			foam = water.a * along;
			if (dot(way_down, way_down) <= 0.01)
				on_river = vec4(CUSTOM1.xy, river_cell * exp2(doubled), 1.0);
		}
	}
	world = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	corner_normal = normalize(MODEL_NORMAL_MATRIX * NORMAL);
	// Falling water is no flat sheet: its clumps stand out of it in front and at the back, and what
	// is between them lies deeper. Its sides stay where they are, or they would come apart.
	float broken = UV2.x > 5.5 ? 0.0 : broken_up(clear_of_rock, UV.y);
	if (broken > 0.0 && dot(way_down, way_down) > 0.01) {
		float clumps = falling_clumps(vec2(on_surface.x, UV.y),
				vec2(0.4)); // smooth enough for the sheet's vertices to follow
		vec3 out_of_it = corner_normal * (clumps - 0.4) * clump_height * broken
				* smoothstep(0.0, 1.5, inside_side);
		world += out_of_it;
		VERTEX += out_of_it; // the falls' sheets aren't turned or scaled
	}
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

// How far a place lies behind what is on the screen there; below zero in front of it. The place is
// there on the way to the screen (x, y and w of its projection), and z in view space. From_depth has
// what of the inverse projection turns a depth into a distance.
float behind_screen(vec3 there, float z, vec4 from_depth, out vec2 uv)
{
	uv = there.xy / there.z * 0.5 + 0.5;
	float shown = textureLod(depth, uv, 0.0).r;
	return (from_depth.x * shown + from_depth.y) / (from_depth.z * shown + from_depth.w) - z;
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
	// The way there is straight on its way to the screen too, so it's projected once, not each step.
	vec3 start = (to_screen * vec4(from, 1.0)).xyw;
	vec3 goes = (to_screen * vec4(towards, 0.0)).xyw;
	vec4 from_depth = vec4(from_screen[2].z, from_screen[3].z, from_screen[2].w, from_screen[3].w);
	for (int i = 0; i < Steps; i++) {
		float z = from.z + towards.z * far;
		if (z > -0.1)
			break; // behind the camera
		float hidden = behind_screen(start + goes * far, z, from_depth, uv);
		if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))))
			break;
		// Something far in front of the place doesn't show what is there.
		if (hidden > 0.0 && hidden < 0.5 + (far - near) * 2.0) {
			for (int j = 0; j < 5; j++) {
				float middle = (near + far) * 0.5;
				if (behind_screen(start + goes * middle, from.z + towards.z * middle, from_depth, uv) > 0.0)
					far = middle;
				else
					near = middle;
			}
			behind_screen(start + goes * far, from.z + towards.z * far, from_depth, uv);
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

// The small waves on the water at a place on its pattern, as how it tilts there. River is the part of
// them that the current makes, where the water runs, from 0 in a lake to 1 where a river is fast.
vec2 waves_at(vec2 place, vec2 current, vec3 fall, float eye_distance, bool lake, bool mirrors, float wind,
		float runs, out vec2 river)
{
	vec2 tilt = ripple_tilt(place, eye_distance);
	if (lake)
		tilt *= mirrors ? mirror_ripples : lake_ripples;
	if (mirrors && wind > 0.0) {
		// Short waves with long crests, stronger where a gust touches the water.
		vec2 waves = ripple(place / vec2(9.0, 3.6) + TIME * vec2(0.01, 0.07))
				+ ripple(place / vec2(4.1, 1.9) + TIME * vec2(-0.02, 0.11)) * 0.7;
		float gust = 0.7 + 0.6 * ripple(place / 160.0 + TIME * 0.003).x;
		tilt += waves * vec2(0.5, 1.0) * wind * max(gust, 0.2)
				/ (1.0 + eye_distance / 90.0);
	}
	river = vec2(0.0);
	if (runs > 0.0) {
		river = river_at(place, current, fall).tilt;
		tilt += river * river_waves * runs / (1.0 + eye_distance / 150.0);
	}
	return tilt;
}

// What a tilt adds to the surface's normal. It is along the surface, which way its pattern runs on it
// (a cotangent frame, from how both change across the screen): across the map on level water, down
// the face on a fall.
vec3 tilted(vec3 surface, vec3 there_x, vec3 there_y, vec2 place_x, vec2 place_y, vec2 tilt)
{
	vec3 dp2perp = cross(there_y, surface);
	vec3 dp1perp = cross(surface, there_x);
	vec3 along_u = dp2perp * place_x.x + dp1perp * place_y.x;
	vec3 along_v = dp2perp * place_x.y + dp1perp * place_y.y;
	float scale = inversesqrt(max(max(dot(along_u, along_u), dot(along_v, along_v)), 1e-12));
	return (along_u * tilt.x + along_v * tilt.y) * scale;
}

void fragment()
{
	if (has_sea && UV.x > 0.5 && is_sea(world.xz))
		discard; // sea.gdshader draws it

	vec3 surface = corner_normal;
	float eye_distance = length(VERTEX);
	bool toxic = UV2.x > 5.5;
	bool lake = UV2.x > 0.5 && !toxic && UV2.y > 0.5;
	int look = clamp(int(UV2.x - 0.5), 0, 4);
	bool swamp = lake && look == 4;
	bool mirrors = lake && UV2.y > 1.5;
	float carries = lake && look == 0 ? murky : 0.0; // only plain water
	vec3 whitest = lake ? foam_colour : vec3(0.95); // a fall's white is foam too
	// How much of it is ice: water that lies flat, not that of a fall.
	float ice = frozen && UV2.x > 0.5 && !toxic
			? smoothstep(0.88, 0.97, surface.y) * (1.0 - smoothstep(0.0, 0.2, UV.y)) : 0.0;
	// Where on the water's own pattern it is: the place across the map, and on a fall's sheet
	// (FallWater) the one along its surface. Going down its face moves on along the way it runs, as
	// going along the river does, and going around to its side moves on across that, so that it looks
	// the same from every side as from above.
	bool falls = dot(way_down, way_down) > 0.01;
	vec2 fall_way = falls ? normalize(way_down) : vec2(0.0);
	float fallen_by = max(UV.y, 0.0);
	vec2 place = falls ? vec2(-fall_way.y, fall_way.x) * on_surface.x + fall_way * on_surface.y
			: world.xz;
	float wind = look == 0 ? max(mirror_wind, lake_wind) : mirror_wind;
	// Down a fall's face it runs as fast as water falls from the river's level.
	float fast = sqrt(dot(running, running) + 2.0 * 9.81 * fallen_by);
	vec3 fall = vec3(fall_way, fallen_by);
	float runs = lake && look == 0 ? smoothstep(0.05, 0.9, fast) : 0.0;
	vec2 river;
	vec2 tilt = waves_at(place, running, fall, eye_distance, lake, mirrors, wind, runs, river);
	// Its waves also show by the light on their sides, where the water mirrors little.
	float glint = 1.0 + clamp((river.x + river.y) * 0.9 * wave_light, -0.75, 1.8) * runs;
	vec4 weed = vec4(0.0);
	if (swamp) {
		float pixel = max(length(dFdx(world.xz)), length(dFdy(world.xz)));
		float below = depth_below(world);
		weed = duckweed_at(world.xz, below, pixel);
		vec4 pads = lily_pads_at(world, pixel);
		weed = vec4(mix(weed.rgb, pads.rgb, pads.a), max(weed.a, pads.a));
		weed.a *= 1.0 - smoothstep(0.0, 0.3, fast); // running water washes it away
		// It holds small waves down, but the rings of bubbles rock it a little.
		tilt = tilt * (1.0 - weed.a) + bubble_rings(world.xz, below) * mix(1.0, 0.3, weed.a);
	}
	tilt *= 1.0 - ice;
	vec3 normal = normalize(surface
			+ tilted(surface, dFdx(world), dFdy(world), dFdx(place), dFdy(place), tilt));
	// Which of its sides the eye sees, from how the surface itself lies: a slope or a fall that rises
	// above the eye is still seen from its front.
	vec3 seen_side = cross(dFdx(world), dFdy(world));
	seen_side *= dot(seen_side, (INV_VIEW_MATRIX * vec4(VIEW, 0.0)).xyz) < 0.0 ? -1.0 : 1.0;
	bool from_behind = dot(seen_side, surface) < 0.0;
	NORMAL = facing_normal(normal, from_behind, VIEW, VIEW_MATRIX, look == 0 ? least_facing : 0.08);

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
		// Murky water shows what it carries there instead.
		RADIANCE.rgb = mix(RADIANCE.rgb, lake_middle[0] * 1.5 * daylight * glint, falling * carries);
		RADIANCE.a = mix(RADIANCE.a, carries, falling);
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
	// Foam, where the current is thrown about or a fall lands, and on along it until it fades, over
	// the next fall too. Ice has none, nor has water that scum or duckweed covers.
	// It gathers against what stands in the current, by how hard that strikes it.
	float strikes = has_standing && foam > 0.0 && on_river.w > 0.999
			? river_standing_at(on_river.xy, running, on_river.z) : 0.0;
	float gathered = foam + strikes * min(dot(running, running), 2.0) * foam_gathers;
	float over = lake && look < 3 ? max(gathered - foam_shows.x, 0.0) : 0.0;
	float thick = over / (over + foam_shows.y) * (1.0 - ice);
	// A film of water on the rock carries none; but by a pillar the eye only looks through little water,
	// and what runs over a fall's lip and down a cliff is thin and takes the river's foam along.
	thick *= max(max(smoothstep(0.1, 0.8, thickness), smoothstep(0.05, 0.4, strikes)),
			falls ? smoothstep(0.02, 0.15, thickness) : 0.0);
	if (thick > 0.0) {
		float bright;
		float white = river_foam_at(place, running, fall, thick, bright);
		ALBEDO = mix(ALBEDO, foam_colour * mix(0.45, 1.0, bright), white);
		EMISSION *= 1.0 - white;
		ROUGHNESS = mix(ROUGHNESS, 0.9, white);
		SPECULAR *= 1.0 - white * 0.8;
		if (mirrors)
			RADIANCE.a *= 1.0 - white;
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
	float free = toxic ? 0.0 : broken_up(clear_of_rock, fallen_by);
	vec2 metres = vec2(max(length(dFdx(world)), length(dFdy(world)))); // that a pixel covers
	if (free > 0.0) {
		vec2 at = vec2(on_surface.x, fallen_by);
		float clumps = falling_clumps(at, metres);
		// Fine spray, which roughens their edges and falls along with them.
		float spray = noise(vec2(at.x / 3.1, (at.y - white_speed * 1.15 * TIME) / 4.7));
		float torn = clumps + (spray - 0.5) * 0.7;
		// The middles of the clumps turn white first, then all of it, thinner between them, so
		// that the white has no edge of its own along the lip.
		float least = mix(1.1, -0.25, free);
		float white = smoothstep(least, least + 0.8, torn) * smoothstep(0.0, 0.4, free);
		// It breaks apart as it falls: the farther down, the more of the thin water between the
		// clumps opens, and what is behind the fall shows through the gaps. Their edges are white.
		float apart = mix(-0.6, 0.25, smoothstep(2.0, 14.0, fallen_by) * free);
		float whole = smoothstep(apart - 0.25, apart + 0.1, torn);
		// Through the gaps in its front the eye sees the dark of the water inside, not its far side.
		// At its sides it's too thin to have an inside, and is white all round.
		white *= from_behind ? mix(1.0, 0.15, smoothstep(0.8, 1.2, inside_side)) : 1.0;
		white = max(white, (1.0 - whole) * free);
		// The light falls on the clumps as they stand out of the sheet, see vertex().
		vec2 beside = vec2(0.15, 0.3);
		vec2 steep = 0.4 * clump_height * free * vec2(falling_clumps(at + vec2(beside.x, 0.0), metres) - clumps,
				falling_clumps(at + vec2(0.0, beside.y), metres) - clumps) / beside;
		vec3 across_face = normalize(cross(vec3(0.0, 1.0, 0.0), surface) + vec3(1e-5, 0.0, 0.0));
		across_face *= dot(surface.xz, fall_way) < 0.0 ? 1.0 : -1.0; // the way that at.x grows
		vec3 down_face = cross(across_face, surface);
		down_face *= down_face.y > 0.0 ? -1.0 : 1.0;
		vec3 lumpy = normalize(surface - across_face * steep.x - down_face * steep.y);
		NORMAL = normalize(mix(NORMAL, facing_normal(lumpy, from_behind, VIEW, VIEW_MATRIX, 0.08), white));
		float lit = smoothstep(-0.1, 1.1, torn);
		// What the water carries shows most where the white is thin, between the clumps.
		vec3 between = mix(vec3(0.42, 0.53, 0.62), lake_shallow[look] * 1.6, carries);
		ALBEDO = mix(ALBEDO, mix(between, whitest, lit), white);
		// Water full of air passes the daylight on through it: it's bright in the shade too.
		EMISSION = mix(EMISSION, whitest * mix(0.06, 0.22, lit) * daylight, white);
		ROUGHNESS = mix(ROUGHNESS, 0.9, white);
		SPECULAR *= 1.0 - white * 0.8;
		ALPHA = max(ALPHA, white) * whole;
	}
	// Its sides fray between the clumps too, but the clumps themselves reach all the way out.
	float side = toxic || !falls ? 0.0 : 0.6 * (1.0 - smoothstep(0.0, 1.0, inside_side));
	side *= smoothstep(0.5, 4.0, fallen_by); // whole at the lip, as wide as the river comes
	if (side > 0.0)
		ALPHA *= smoothstep(side * 1.4 - 0.35, side * 1.4,
				falling_clumps(vec2(on_surface.x, fallen_by), metres));
	// What isn't there can't hide anything, nor can the thin edges of white clumps: the mist behind
	// them would be missing along a dark line.
	if (ALPHA < mix(0.02, 0.5, max(free, side)))
		discard;
	ALBEDO = working(ALBEDO);
	EMISSION = working(EMISSION);
	if (mirrors)
		RADIANCE.rgb = working(RADIANCE.rgb);
}

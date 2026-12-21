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
// thins out over the lip, and breaks up into white strands with the wet rock between them.
shader_type spatial;
render_mode cull_disabled, depth_draw_always; // or a pool would show through the fall before it

#include "res://water.gdshaderinc"
#include "res://sea_map.gdshaderinc"
#include "res://ground_depth.gdshaderinc"
#include "res://swamp.gdshaderinc"
#include "res://river.gdshaderinc"

global uniform float daylight; // 1 by day, and near 0 at night
uniform bool has_sea = false;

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
uniform float own_colour : hint_range(0.0, 1.0) = 0.65; // how much of it clean water mirrors no sky
uniform float least_facing : hint_range(0.0, 0.1) = 0.08; // of clean water, see facing_normal()
uniform float river_waves : hint_range(0.0, 1.0) = 0.22; // how steep they are where it runs fast
uniform vec3 river_colour : source_color = vec3(0.09, 0.2, 0.24);

// The mats of algae that float on ponds with scum, dark where they are thin.
uniform sampler2D scum_noise : filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec3 scum_dark : source_color = vec3(0.16, 0.19, 0.08);
uniform vec3 scum_light : source_color = vec3(0.37, 0.37, 0.17);
uniform vec2 scum_cover = vec2(0.72, 0.28); // the share it covers by the shore, and where it's deep

uniform vec3 toxic_glow : source_color = vec3(0.22, 1.0, 0.08);

uniform vec3 foam_colour: source_color = vec3(1.0, 0.98, 0.94); // the sky makes it bluer
uniform float fall_speed = 6.5; // metres a second, of the slowest strands

varying vec3 world;
varying vec3 surface;
varying vec3 tint;
varying vec4 near_fall; // CUSTOM0

void vertex()
{
	near_fall = CUSTOM0;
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

// How much of a place on a fall is white water. The distance down goes on over the lip and the foot,
// so nothing breaks off there. Fallen is how much of the pool's look is gone, and grain is how
// bright the white is.
float white_water(vec3 place, vec2 way, float fall, out float fallen, out float grain)
{
	vec2 down = vec2(dot(place.xz, vec2(-way.y, way.x)), dot(place.xz, way) - place.y);
	float bent = (noise(vec2(0.3, down.y / 170.0)) - 0.5) * 1.2;
	float across = down.x + bent;
	float sheets = noise(vec2(across / 8.0, (down.y - fall_speed * TIME) / 150.0));
	float strands = noise(vec2(across / 3.3, (down.y - fall_speed * 1.2 * TIME) / 60.0));
	grain = noise(vec2(across / 1.2, (down.y - fall_speed * 1.45 * TIME) / 13.0));
	// The rock under it stays where it is: ledges that the water breaks on, and ribs that split it.
	float ledges = noise(vec2(down.x / 75.0, down.y / 19.0)) - 0.5;
	float ribs = smoothstep(0.52, 0.72, noise(vec2(across / 17.0 + 0.4, down.y / 110.0)));
	fallen = smoothstep(0.3, 0.8, fall + (sheets - 0.5) * 0.4);
	float density = sheets * 0.4 + strands * 0.4 + grain * 0.2 + ledges * 0.2 - ribs * 0.12;
	return smoothstep(0.24, 0.58, density - (1.0 - fallen) * 0.5) * smoothstep(0.2, 0.7, fallen);
}

// How much of a pool foam covers where a fall lands. It drifts away from there and thins out.
float foam_at(vec2 place, vec2 way, float splash)
{
	vec2 along = vec2(dot(place, way), dot(place, vec2(-way.y, way.x)));
	float patches = noise((along - vec2(1.3 * TIME, 0.0)) / vec2(19.0, 14.0));
	float torn = noise((along - vec2(0.9 * TIME, 0.0)) / vec2(5.3, 7.1) + patches * 0.3);
	float bubbles = noise((along - vec2(1.6 * TIME, 0.0)) / 1.7);
	float height = patches * 0.4 + torn * 0.4 + bubbles * 0.2;
	return smoothstep(0.42, 0.62, height + splash * 0.8 - 0.42);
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
	vec2 tilt = ripple_tilt(world.xz, eye_distance);
	if (lake)
		tilt *= mirrors ? mirror_ripples : lake_ripples;
	if (mirrors && mirror_wind > 0.0) {
		// Short waves with long crests, stronger where a gust touches the water.
		vec2 waves = ripple(world.xz / vec2(9.0, 3.6) + TIME * vec2(0.01, 0.07))
				+ ripple(world.xz / vec2(4.1, 1.9) + TIME * vec2(-0.02, 0.11)) * 0.7;
		float gust = 0.7 + 0.6 * ripple(world.xz / 160.0 + TIME * 0.003).x;
		tilt += waves * vec2(0.5, 1.0) * mirror_wind * max(gust, 0.2)
				/ (1.0 + eye_distance / 90.0);
	}
	River river = River(vec2(0.0), 0.0);
	float runs = 0.0; // from 0 in a lake to 1 where a river is fast
	if (lake && look == 0) {
		vec2 speed = river_speed_at(world.xz);
		runs = smoothstep(0.15, 1.1, length(speed));
		if (runs > 0.0) {
			river = river_at(world.xz, speed);
			tilt += river.tilt * river_waves * runs * mix(1.3, 0.35, river.streaks)
					/ (1.0 + eye_distance / 150.0);
		}
	}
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
	vec3 normal = normalize(surface + vec3(tilt.x, 0.0, tilt.y));
	if (near_fall.z > 0.0) {
		// Falls are seen from the front also where they are higher than the camera.
		vec3 turned = (VIEW_MATRIX * vec4(normal, 0.0)).xyz;
		float front = dot((VIEW_MATRIX * vec4(surface, 0.0)).xyz, VIEW) < 0.0 ? -1.0 : 1.0;
		NORMAL = normalize(turned * front + VIEW * max(0.08 - dot(turned * front, VIEW), 0.0));
	} else {
		NORMAL = facing_normal(normal, VIEW, VIEW_MATRIX, look == 0 ? least_facing : 0.08);
	}

	float thickness = max(thickness_at(SCREEN_UV, INV_PROJECTION_MATRIX, eye_distance), 0.0);
	vec3 clear;
	vec3 behind = see_through(lake ? vec4(COLOR.rgb, 0.0) : COLOR, SCREEN_UV, tilt,
			INV_PROJECTION_MATRIX, eye_distance, thickness, clear);

	if (lake) {
		// Things in the water, such as reeds, are nearer to the surface than the ground.
		float below = depth_below(world);
		float seen = min(below, thickness * abs(dot(VIEW, VIEW_MATRIX[1].xyz)));
		float through = exp(-seen / lake_clear[look]);
		vec3 deep = lake_at(look, below);
		// The current stirs up lighter water, most of all in its streaks.
		deep = mix(deep, river_colour, runs * (0.12 + 0.3 * river.streaks));
		// From above, where it mirrors little, its waves only show by the light on their sides.
		deep *= 1.0 + clamp((river.tilt.x + river.tilt.y) * 0.9, -0.6, 1.2) * runs;
		ALBEDO = deep * (1.0 - through);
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
		// A desert's big lake keeps its own colour far away, where it would mirror little but the sky.
		if (look == 0 && own_colour > 0.0)
			RADIANCE = vec4(mix(lake_middle[0] * 1.5 * daylight, RADIANCE.rgb, RADIANCE.a),
					mix(own_colour * daylight, 1.0, RADIANCE.a)); // at night only the sky is left to see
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
	float shore = 0.15; // metres, so that there is no hard line along it
	if (dot(near_fall.xy, near_fall.xy) > 0.01 && near_fall.z + near_fall.w > 0.0) {
		vec2 way = normalize(near_fall.xy);
		float fallen;
		float grain;
		float white = white_water(world, way, near_fall.z, fallen, grain);
		white = max(white, foam_at(world.xz, way, near_fall.w));
		// It runs fast over the lip, which clouds it. Between the strands farther down there is only
		// a thin film, which makes the rock dark.
		float cloudy = smoothstep(0.0, 0.35, near_fall.z);
		vec3 water = lake ? lake_middle[look] : tint;
		ALBEDO = mix(ALBEDO, water, cloudy * 0.85);
		ALBEDO = mix(ALBEDO * (1.0 - fallen * 0.4), foam_colour * mix(0.62, 1.0, grain), white);
		EMISSION *= mix(1.0, 0.15, cloudy) * (1.0 - white);
		ROUGHNESS = mix(mix(ROUGHNESS, 0.25, fallen), 0.8, white);
		SPECULAR *= (1.0 - white * 0.8) * (1.0 - fallen * 0.6);
		// Its sides fray where it runs over the rock.
		float film = depth_below(world) * surface.y - max(grain - 0.35, 0.0) * 0.5;
		shore = mix(shore, 0.04, fallen);
		ALPHA = smoothstep(0.0, shore, thickness) * mix(1.0, smoothstep(0.0, 0.14, film), cloudy);
	} else {
		ALPHA = smoothstep(0.0, shore, thickness);
	}
	if (ALPHA < 0.02)
		discard; // what isn't there can't hide anything
}

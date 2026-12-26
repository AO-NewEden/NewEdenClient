// SPDX-License-Identifier: GPL-3.0-only
// Rubi-Ka's sky by day and by night. RubiKaSky says where the suns, the moons and the rings are, and
// how much of it is day.
//
// By day there are two suns. The original game draws the large one as a wide orange glow around a
// blue one, and the small one the other way around, so that both are white in the middle. When they
// rise and set, the horizon glows orange and maroon.
//
// By night there are the original game's stars and galaxies, with the planet's three moons and its
// rings in front of them, and the air's faint glow above the horizon. The stars are a map of the
// sky, see src/data/sky_dome.h.
shader_type sky;

uniform float day : hint_range(0.0, 1.0) = 1.0;
uniform float twilight : hint_range(0.0, 1.0) = 0.0;

uniform vec3 day_top : source_color = vec3(0.22, 0.4, 0.68);
uniform vec3 day_horizon : source_color = vec3(0.72, 0.74, 0.74);
uniform vec3 day_ground : source_color = vec3(0.3, 0.36, 0.42);
uniform vec3 day_ground_horizon : source_color = vec3(0.66, 0.7, 0.72);

// The large and the small sun.
uniform vec3 sun_directions[2];
uniform float sun_strengths[2]; // 1 high in the sky, and 0 well below the horizon
uniform float sun_shares[2]; // how much of them the moons leave uncovered
uniform vec3 orange : source_color = vec3(1.0, 0.608, 0.216);
uniform vec3 blue : source_color = vec3(0.392, 0.608, 1.0);
uniform float sun_radii[2]; // degrees
uniform float sun_brightness = 1.6;
uniform vec3 dusk_near : source_color = vec3(1.0, 0.42, 0.12); // the horizon by the large sun
uniform vec3 dusk_far : source_color = vec3(0.5, 0.1, 0.13); // and around it

uniform sampler2D stars : source_color, filter_linear, repeat_enable, hint_default_black;
uniform float lowest = -12.0; // degrees above the horizon, of the map's last row
uniform float star_brightness = 1.1;

// The large, the small and the medium moon. By day they are pale, and can cover a sun.
uniform bool has_moons = false;
uniform sampler2D moon_picture : source_color, filter_linear_mipmap, repeat_disable;
uniform vec3 moon_directions[3];
uniform vec3 moon_colours[3] : source_color;
uniform float moon_radii[3]; // degrees
uniform float moon_brightness = 0.75;
uniform float day_moon_blur = 0.03; // of their edges by day, in their radii; thin, or they lose them
uniform float night_moon_blur = 0.015;
uniform float day_moons = 0.4; // how opaque their sunlit parts are by day
uniform float moon_through_air = 0.3; // how much of their light comes through the air by day
// How much brighter each is by day, and how much its own colour takes the place of the sky's. The
// smaller two are red and blue, and else hardly show.
uniform vec3 day_moon_gains = vec3(1.0, 2.0, 12.0);
uniform vec3 day_moon_tints = vec3(0.0, 0.2, 0.2);

// The rings lie around the planet's equator, as the original's opening film shows them. From here,
// north of the equator, they are an arch from east to west, highest in the south.
uniform sampler2D ring_noise : filter_linear, repeat_enable;
uniform float ring_turns[3]; // of the inner, the middle and the outer one, from 0 to 1
uniform vec3 ring_colour : source_color = vec3(0.3, 0.4, 0.58);
uniform float ring_brightness = 0.6;
uniform float shadow_reach = 2.7; // how far out the planet's shadow ends, in its radii
uniform float latitude = 37.45; // degrees north; the higher, the lower the arch

uniform vec3 air_colour : source_color = vec3(0.13, 0.17, 0.25);
uniform vec3 night_ground : source_color = vec3(0.03, 0.04, 0.06);

// The weather. Cirrus is how well the thin, high clouds show, and storm how much blowing sand hides
// the sky. The clouds are a map, see src/data/cirrus_map.h.
uniform float cirrus : hint_range(0.0, 1.0) = 0.0;
uniform sampler2D cloud_map : filter_linear_mipmap_anisotropic, repeat_enable, hint_default_black;
uniform float cloud_scale = 0.3; // of the map, for the distance to a place right above us
uniform vec2 cloud_drift = vec2(0.0); // towards the east and the north, in sides of the map
uniform vec3 cloud_colour : source_color = vec3(0.95, 0.96, 0.98);
uniform float storm : hint_range(0.0, 1.0) = 0.0;
uniform vec3 sand_colour : source_color = vec3(0.7, 0.5, 0.32); // as bright as the hour makes it

#include "res://aurora.gdshaderinc"
#include "res://working_colour.gdshaderinc"

// Adds a sun to the sky: a disc that is white in its middle, and a glow around it.
// Covered is how much a moon hides of what is behind it there.
vec3 with_sun(vec3 sky, vec3 eye, int which, vec3 glow, float covered)
{
	float radius = sun_radii[which];
	float strength = sun_strengths[which];
	float away = degrees(acos(clamp(dot(eye, sun_directions[which]), -1.0, 1.0))) / radius;
	float beyond = max(away - 1.0, 0.0);
	// Orange added to a blue sky would be pink, so most of the glow covers the sky instead. In an
	// eclipse a part of it is left around the moon.
	float glowing = strength * mix(0.4, 1.0, sun_shares[which]);
	glowing *= mix(1.0, 0.5 * sun_shares[which], covered); // the air in front of a moon glows too
	sky = mix(sky + glow * 0.12 * exp(-beyond / 4.0) * glowing, glow * 1.25,
			(0.8 * exp(-beyond / 0.6) + 0.2 * exp(-beyond / 2.5)) * glowing);
	float edge = max(fwidth(away), 0.03);
	vec3 disc = mix(vec3(1.0), glow, smoothstep(0.45, 1.05, away) * 0.75) * sun_brightness;
	// Near the horizon, the air takes the white out of it.
	disc = mix(glow * 1.3, disc, strength);
	return mix(disc, sky, max(smoothstep(1.0 - edge, 1.0, away), covered));
}

vec3 day_sky(float up)
{
	vec3 colour = mix(day_top, day_horizon, pow(1.0 - max(up, 0.0), 4.0));
	vec3 ground = mix(day_ground, day_ground_horizon, pow(1.0 + min(up, 0.0), 30.0));
	return mix(ground, colour, step(0.0, up));
}

float band(float place, float inner, float outer, float inner_edge, float outer_edge)
{
	return smoothstep(inner - inner_edge, inner + inner_edge, place)
			* (1.0 - smoothstep(outer - outer_edge, outer + outer_edge, place));
}

// How much of the rings there is in a direction. Distances are in radii of the planet, from its
// middle.
float rings(vec3 eye)
{
	vec3 axis = vec3(0.0, sin(radians(latitude)), -cos(radians(latitude))); // to the north pole
	vec3 here = vec3(0.0, 1.0, 0.0);
	float towards = dot(eye, axis);
	if (towards > -0.001)
		return 0.0; // on the other side of the sky
	vec3 place = here - eye * dot(here, axis) / towards;
	float away = length(place);
	if (away > 3.4)
		return 0.0;

	float density = 0.5 * band(away, 1.42, 1.52, 0.03, 0.03) + 0.8 * band(away, 1.75, 2.15, 0.06, 0.1)
			+ 0.6 * band(away, 2.4, 3.0, 0.08, 0.2) + 0.1 * band(away, 1.4, 3.0, 0.1, 0.3);
	// Soft ringlets, and dust that gathers along them and turns with its ring.
	float ringlets = textureLod(ring_noise, vec2(away * 0.45, 0.37), 0.0).r;
	const vec3 east = vec3(1.0, 0.0, 0.0);
	float around = atan(dot(place, east), dot(place, cross(axis, east))) / TAU;
	around -= ring_turns[away < 1.63 ? 0 : (away < 2.27 ? 1 : 2)];
	float dust = textureLod(ring_noise, vec2(away * 0.6, around * 3.0), 0.0).r * 0.6
			+ textureLod(ring_noise, vec2(away * 2.3, around * 13.0), 0.0).r * 0.4;
	density *= 0.6 + 0.4 * smoothstep(0.25, 0.75, ringlets) + 0.9 * (dust - 0.5);

	// The planet's round shadow falls on the part behind it. With the sun exactly on their plane it
	// would be a straight strip that never ends; Joe wants to see that the planet is round.
	vec3 sun = sun_directions[0];
	float behind = clamp(-dot(place, sun), 0.0, shadow_reach - 1.0);
	float lit = smoothstep(0.95, 1.08, length(place + sun * behind));
	return density * mix(0.06, 1.0, lit);
}

// The moon that is seen in a direction, and in its alpha how much it hides what is behind it. Dark is
// how bright its dark side is, compared with the other. Blur is how wide its edge fades out to both
// sides, in its radii. Gains is how much brighter each moon is made. Filtered is what its sunlit part
// leaves of the light of a day sky.
vec4 moons(vec3 eye, float dark, float blur, vec3 gains, out vec3 filtered)
{
	const int far_to_near[3] = {1, 2, 0};
	vec4 seen = vec4(0.0);
	filtered = vec3(1.0);
	for (int k = 0; k < 3 && has_moons; k++) {
		int i = far_to_near[k];
		vec3 middle = moon_directions[i];
		if (dot(eye, middle) <= 0.0)
			continue;
		// A place on its disc, from -1 to 1.
		vec3 right = normalize(cross(vec3(0.0, 1.0, 0.0), middle));
		vec3 above = cross(middle, right);
		vec2 disc = vec2(dot(eye, right), dot(eye, above)) / sin(radians(moon_radii[i]));
		float from_middle = length(disc);
		float pixel = max(fwidth(from_middle), 0.002);
		float solid = 1.0 - smoothstep(1.0 - max(pixel, blur), 1.0 + blur, from_middle);
		if (solid <= 0.0)
			continue;
		disc /= max(from_middle, 1.0); // the blur outside goes on with the edge's colours
		float towards = sqrt(max(1.0 - from_middle * from_middle, 0.0));
		vec3 normal = right * disc.x + above * disc.y - middle * towards;
		float lit = smoothstep(-0.05, 0.6, dot(normal, sun_directions[0])); // makes its phases
		// The picture lies on the half of the sphere that faces us, from its middle to the rim. So it
		// grows denser towards the rim, where it turns away. The smaller copies keep it smooth there,
		// and where the edge is blurred.
		float angle = asin(min(from_middle, 1.0)) / (0.5 * PI);
		vec2 place = disc / max(length(disc), 0.0001) * angle * 0.485;
		float texels = pixel * float(textureSize(moon_picture, 0).x) * 0.485 / (0.5 * PI)
				/ max(towards, 0.12);
		float lod = max(log2(max(texels, 1.0)), 2.0 * smoothstep(1.0 - 2.0 * blur, 1.0, from_middle));
		vec3 surface = textureLod(moon_picture, vec2(0.5) + vec2(place.x, -place.y), lod).rgb;
		float turned = mix(0.6, 1.0, sqrt(towards)); // the rim gives us less light
		vec3 colour = surface * moon_colours[i] * moon_brightness * gains[i] * (dark + lit)
				* turned;
		seen = vec4(mix(seen.rgb, colour, solid), max(seen.a, solid));
		filtered = mix(filtered, mix(vec3(1.0), moon_colours[i], day_moon_tints[i] * lit), solid);
	}
	return seen;
}

vec3 night_sky(vec3 eye, float up)
{
	vec2 place = vec2(atan(eye.x, -eye.z) / TAU, (90.0 - up) / (90.0 - lowest));
	// Thick air near the horizon hides the stars.
	float clear = smoothstep(0.0, 22.0, up);
	vec3 colour = textureLod(stars, place, 0.0).rgb * star_brightness * clear;

	// The dark side of a moon still hides the stars behind it.
	vec3 filtered; // only for the day
	vec4 moon = moons(eye, 0.015, mix(night_moon_blur, day_moon_blur, day), vec3(1.0), filtered);
	colour = mix(colour, moon.rgb * mix(0.55, 1.0, clear), moon.a);

	// The moons are farther away than the rings.
	float ring = rings(eye);
	colour = colour * (1.0 - ring * 0.45) + ring_colour * ring_brightness * ring * mix(0.35, 1.0, clear);

	float haze = exp(-max(up, 0.0) / 14.0);
	colour += air_colour * mix(0.22, 1.0, haze);
	return mix(night_ground, colour, smoothstep(-1.0, 0.0, up));
}

// How much of the sky the clouds cover in a direction.
float cirrus_at(vec3 eye)
{
	// A layer that bends down towards the horizon, so that the far clouds aren't only thin lines.
	vec2 place = eye.xz / (max(eye.y, 0.0) + 0.24) * cloud_scale;
	float ice = texture(cloud_map, place + vec2(-cloud_drift.x, cloud_drift.y)).r;
	return ice * cirrus * smoothstep(0.02, 0.15, eye.y);
}

void sky()
{
	float height = clamp(EYEDIR.y, -1.0, 1.0);
	float up = degrees(asin(height));
	vec3 colour = vec3(0.0);
	if (day < 1.0)
		colour = night_sky(EYEDIR, up) * (1.0 - day);
	vec3 filtered;
	vec4 moon = moons(EYEDIR, 0.0, mix(night_moon_blur, day_moon_blur, day), day_moon_gains,
			filtered);
	if (day > 0.0) {
		// By day the part of a moon that the sun shines on is pale, with some of its own colour, and
		// nothing shows of the rest: the bright air is in front of it. Squared for a softer edge.
		float clear = smoothstep(0.0, 0.1, height);
		float shown = moon.a * moon.a * day_moons * clear;
		vec3 air = day_sky(height) * mix(vec3(1.0), filtered, clear);
		colour += (air + moon.rgb * moon_through_air * shown) * day;
	}

	if (twilight > 0.0) {
		vec2 sun = normalize(sun_directions[0].xz);
		float near = max(dot(normalize(EYEDIR.xz + vec2(1e-5)), sun), 0.0);
		vec3 glow = mix(dusk_far, dusk_near, pow(near, 6.0) * exp(-max(up, 0.0) / 9.0));
		float reach = exp(-abs(up) / mix(9.0, 20.0, near * near));
		colour = mix(colour, glow, twilight * reach * mix(0.25, 0.9, near * near));
	}
	if (height >= 0.0) {
		colour = with_sun(colour, EYEDIR, 1, blue, moon.a);
		colour = with_sun(colour, EYEDIR, 0, mix(vec3(1.0, 0.2, 0.05), orange, sun_strengths[0]),
				moon.a);
	}
	if (cirrus > 0.0 && height > 0.0) {
		// White by day, burning by the rising and the setting sun, and at night only just there.
		float near = max(dot(EYEDIR, sun_directions[0]), 0.0);
		vec3 lit = cloud_colour * mix(vec3(0.028, 0.036, 0.055), vec3(0.9), day);
		lit = mix(lit, mix(dusk_far, dusk_near, 0.35 + 0.65 * near) * 1.1, twilight * 0.8);
		colour = mix(colour, lit, cirrus_at(EYEDIR) * 0.9);
	}
	if (AT_CUBEMAP_PASS) // only for what mirrors the sky, see aurora.gdshader
		colour += aurora_light(EYEDIR, 12);
	if (storm > 0.0) {
		// The sand is thickest near the ground. Overhead, the suns are pale discs behind it.
		float cover = 1.0 - pow(1.0 - storm, 1.5) * (1.0 - storm * 0.5);
		cover *= mix(1.0, mix(0.97, 0.86, day), smoothstep(0.1, 0.9, height));
		colour = mix(colour, sand_colour, cover);
	}
	COLOR = working(colour);
}

// SPDX-License-Identifier: GPL-3.0-only
// Rubi-Ka's night sky: the original game's stars and galaxies, with its three moons in front of them,
// and the air's faint glow above the horizon. The stars are a map of the sky, see
// src/data/sky_dome.h.
shader_type sky;

uniform sampler2D stars : source_color, filter_linear, repeat_enable, hint_default_black;
uniform float lowest = -12.0; // degrees above the horizon, of the map's last row
uniform float star_brightness = 1.1;

// The large, the small and the medium moon, as far apart as the game's models of them.
uniform bool has_moons = false;
uniform sampler2D moon_picture : source_color, filter_linear_mipmap, repeat_disable;
uniform vec3 moon_directions[3];
uniform vec3 moon_colours[3] : source_color;
const float moon_radii[3] = {12.0, 3.0, 6.0}; // degrees
uniform float moon_brightness = 0.75;
// Where the sun is, below the horizon. It lights the moons, and so makes their phases.
uniform vec3 sun_direction = vec3(0.45, -0.35, 0.82);

uniform vec3 air_colour : source_color = vec3(0.13, 0.17, 0.25);
uniform vec3 ground_colour : source_color = vec3(0.03, 0.04, 0.06);

void sky()
{
	float up = degrees(asin(clamp(EYEDIR.y, -1.0, 1.0)));
	vec2 place = vec2(atan(EYEDIR.x, -EYEDIR.z) / TAU, (90.0 - up) / (90.0 - lowest));
	// Thick air near the horizon hides the stars.
	float clear = smoothstep(0.0, 22.0, up);
	vec3 colour = textureLod(stars, place, 0.0).rgb * star_brightness * clear;

	for (int i = 0; i < 3 && has_moons; i++) {
		vec3 middle = normalize(moon_directions[i]);
		if (dot(EYEDIR, middle) <= 0.0)
			continue;
		// A place on its disc, from -1 to 1. The picture shows the disc from edge to edge.
		vec3 right = normalize(cross(vec3(0.0, 1.0, 0.0), middle));
		vec3 above = cross(middle, right);
		vec2 disc = vec2(dot(EYEDIR, right), dot(EYEDIR, above)) / sin(radians(moon_radii[i]));
		float from_middle = length(disc);
		float pixel = max(fwidth(from_middle), 0.002);
		float solid = 1.0 - smoothstep(1.0 - pixel, 1.0, from_middle);
		if (solid <= 0.0)
			continue;
		float towards = sqrt(max(1.0 - from_middle * from_middle, 0.0));
		vec3 normal = right * disc.x + above * disc.y - middle * towards;
		float lit = smoothstep(-0.05, 0.6, dot(normal, normalize(sun_direction)));
		vec3 surface = texture(moon_picture, vec2(0.5) + vec2(disc.x, -disc.y) * 0.485).rgb;
		// Its dark side still hides the stars behind it.
		vec3 moon = surface * moon_colours[i] * moon_brightness * (0.015 + lit);
		colour = mix(colour, moon * mix(0.55, 1.0, clear), solid);
	}

	float haze = exp(-max(up, 0.0) / 14.0);
	colour += air_colour * mix(0.22, 1.0, haze);
	COLOR = mix(ground_colour, colour, smoothstep(-1.0, 0.0, up));
}

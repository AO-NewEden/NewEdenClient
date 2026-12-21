// SPDX-License-Identifier: GPL-3.0-only
// Rubi-Ka's day sky with its two suns. The original game draws the large one as a wide orange glow
// around a blue one, and the small one the other way around, so that both are white in the middle.
//
// The first two directional lights that show in the sky say where the large and the small sun are.
shader_type sky;

uniform vec3 top_colour : source_color = vec3(0.22, 0.4, 0.68);
uniform vec3 horizon_colour : source_color = vec3(0.72, 0.74, 0.74);
uniform vec3 ground_colour : source_color = vec3(0.3, 0.36, 0.42);
uniform vec3 ground_horizon_colour : source_color = vec3(0.66, 0.7, 0.72);

uniform vec3 orange : source_color = vec3(1.0, 0.608, 0.216);
uniform vec3 blue : source_color = vec3(0.392, 0.608, 1.0);
uniform float large_radius = 2.4; // degrees
uniform float small_radius = 1.1;
uniform float disc_brightness = 1.6;

// Adds a sun to the sky: a disc that is white in its middle, and a glow around it.
vec3 with_sun(vec3 sky, vec3 eye, vec3 towards, float radius, vec3 glow)
{
	float away = degrees(acos(clamp(dot(eye, towards), -1.0, 1.0))) / radius;
	float beyond = max(away - 1.0, 0.0);
	// Orange added to a blue sky would be pink, so most of the glow covers the sky instead.
	sky = mix(sky + glow * 0.12 * exp(-beyond / 4.0), glow * 1.25,
			0.8 * exp(-beyond / 0.6) + 0.2 * exp(-beyond / 2.5));
	float edge = max(fwidth(away), 0.03);
	vec3 disc = mix(vec3(1.0), glow, smoothstep(0.45, 1.05, away) * 0.75) * disc_brightness;
	return mix(disc, sky, smoothstep(1.0 - edge, 1.0, away));
}

void sky()
{
	float up = clamp(EYEDIR.y, -1.0, 1.0);
	vec3 colour = mix(top_colour, horizon_colour, pow(1.0 - max(up, 0.0), 4.0));
	if (LIGHT1_ENABLED)
		colour = with_sun(colour, EYEDIR, LIGHT1_DIRECTION, small_radius, blue);
	if (LIGHT0_ENABLED)
		colour = with_sun(colour, EYEDIR, LIGHT0_DIRECTION, large_radius, orange);
	vec3 ground = mix(ground_colour, ground_horizon_colour, pow(1.0 + min(up, 0.0), 30.0));
	COLOR = mix(ground, colour, step(0.0, up));
}

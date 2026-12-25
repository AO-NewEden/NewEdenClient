// SPDX-License-Identifier: GPL-3.0-only
// What all water and other liquids have in common.

uniform sampler2D ripples : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D screen : hint_screen_texture, filter_linear, repeat_disable;
uniform sampler2D depth : hint_depth_texture, filter_nearest, repeat_disable;

uniform float ripple_height : hint_range(0.0, 1.0) = 0.25;
uniform float murk : hint_range(0.0, 1.0) = 0.22; // how much of the light every metre takes
uniform float refraction : hint_range(0.0, 0.1) = 0.035;

vec2 ripple(vec2 place)
{
	return texture(ripples, place).xy * 2.0 - 1.0;
}

// Two sets of small waves cross each other, over a slow swell. They calm down far away.
vec2 ripple_tilt(vec2 place, float distance_to_eye)
{
	vec2 tilt = ripple(place / 13.0 + TIME * vec2(0.03, 0.02))
			+ ripple(place.yx / 8.0 + TIME * vec2(-0.02, 0.03)) * 0.7
			+ ripple(place / 70.0 + TIME * vec2(0.004, 0.002)) * 1.4;
	return tilt * ripple_height / (1.0 + distance_to_eye / 120.0);
}

// Turns a surface's normal from the world's directions into the camera's. The far side of a wave would
// face away from the camera and reflect the ground, so bend it back a little. Seen from behind, as
// from below, the surface faces the other way.
// The least is how much it always faces the camera. It lifts what the surface mirrors far away, so it
// has to be small where that should show the other shore.
vec3 facing_normal(vec3 normal, bool from_behind, vec3 to_camera, mat4 to_view, float least)
{
	vec3 turned = (to_view * vec4(from_behind ? -normal : normal, 0.0)).xyz;
	return normalize(turned + to_camera * max(least - dot(turned, to_camera), 0.0));
}

// How many metres of liquid lie between its surface and whatever is behind it there.
float thickness_at(vec2 uv, mat4 from_screen, float surface_distance)
{
	vec4 behind = from_screen * vec4(uv * 2.0 - 1.0, texture(depth, uv).r, 1.0);
	return length(behind.xyz / behind.w) - surface_distance;
}

// What is seen through the liquid, and in clear, how much of the light gets through.
// The colour isn't linear, and its alpha is how hard the liquid is to see through.
vec3 see_through(vec4 colour, vec2 uv, vec2 tilt, mat4 from_screen, float surface_distance,
		float thickness, out vec3 clear)
{
	// Bend what lies behind, unless that would show something in front of the surface.
	vec2 bent = uv + tilt * refraction * clamp(thickness / 3.0, 0.0, 1.0);
	float through = thickness_at(bent, from_screen, surface_distance);
	if (through < 0.0) {
		bent = uv;
		through = thickness;
	}

	// The liquid swallows the colours it doesn't have first. Even shallow water keeps a little of
	// its own colour.
	vec3 hue = colour.rgb / max(max(colour.r, max(colour.g, colour.b)), 0.02);
	clear = exp(-(1.15 - hue) * murk * colour.a * through);
	clear = min(clear, vec3(1.0 - 0.4 * colour.a));
	return textureLod(screen, bent, 0.0).rgb * clear;
}

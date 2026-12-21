// SPDX-License-Identifier: GPL-3.0-only
// Draws lakes, rivers and other liquids. COLOR is the liquid's colour, and its alpha how hard it is
// to see through. UV.x is how much it glows. UV.y is 1 for water that can be part of the open sea.
// UV2.x is 1 for clean water, 2 for swamp water, 3 for the brown water of deserts and 4 for their
// ponds with scum. UV2.y is 1 for liquids that lie still, and 2 if they also mirror the land around
// them.
//
// Still water is calm, clear at its edge, and changes colour as it gets deeper. The biome of the
// playfield decides its looks, see lakeLook(). Slime and the like only get darker.
shader_type spatial;
render_mode cull_disabled;

#include "res://water.gdshaderinc"
#include "res://sea_map.gdshaderinc"

uniform bool has_sea = false;
uniform sampler2D ground_heights : filter_nearest, repeat_disable; // one for each of its corners

// Still water's colours at these depths in metres, for each kind of water in UV2.x.
uniform vec4 lake_depths = vec4(1.2, 3.5, 6.5, 10.0);
uniform vec3 lake_shallow[4] : source_color;
uniform vec3 lake_middle[4] : source_color;
uniform vec3 lake_deep[4] : source_color;
uniform vec3 lake_deepest[4] : source_color;
uniform float lake_clear[4]; // metres that let about a third of the light through
uniform float lake_ripples : hint_range(0.0, 1.0) = 0.3; // of the ripples on other liquids
uniform float mirror_ripples : hint_range(0.0, 1.0) = 0.12;

// The mats of algae that float on ponds with scum, dark where they are thin.
uniform sampler2D scum_noise : filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec3 scum_dark : source_color = vec3(0.16, 0.19, 0.08);
uniform vec3 scum_light : source_color = vec3(0.37, 0.37, 0.17);
uniform vec2 scum_cover = vec2(0.72, 0.28); // the share it covers by the shore, and where it's deep

varying vec3 world;
varying vec3 surface;
varying vec3 tint;

void vertex()
{
	world = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	surface = normalize(MODEL_NORMAL_MATRIX * NORMAL);
	tint = pow(COLOR.rgb, vec3(2.2));
}

// How deep the liquid is here, down to the triangles that the ground is drawn with.
float depth_here()
{
	ivec2 last = textureSize(ground_heights, 0) - 1;
	vec2 cell = clamp(cell_at(world.xz), vec2(0.0), vec2(last) - 0.001);
	ivec2 corner = ivec2(cell);
	vec2 part = cell - vec2(corner);
	float east = texelFetch(ground_heights, corner + ivec2(1, 0), 0).r;
	float north = texelFetch(ground_heights, corner + ivec2(0, 1), 0).r;
	float height;
	if (part.x + part.y < 1.0) {
		float near = texelFetch(ground_heights, corner, 0).r;
		height = near + (east - near) * part.x + (north - near) * part.y;
	} else {
		float far = texelFetch(ground_heights, corner + ivec2(1, 1), 0).r;
		height = far + (north - far) * (1.0 - part.x) + (east - far) * (1.0 - part.y);
	}
	return max(world.y - height, 0.0);
}

vec3 lake_at(int look, float depth_below)
{
	vec3 colour = mix(lake_shallow[look], lake_middle[look],
			smoothstep(lake_depths.x, lake_depths.y, depth_below));
	colour = mix(colour, lake_deep[look], smoothstep(lake_depths.y, lake_depths.z, depth_below));
	return mix(colour, lake_deepest[look], smoothstep(lake_depths.z, lake_depths.w, depth_below));
}

// The colour of the scum at a place, and in its alpha how much of it covers the water. Large
// patches are torn into smaller ones, and most of them gather in the shallows. Around them, more of
// it hangs just below the surface; sunken is how much.
vec4 scum_at(vec2 place, float depth_below, out float sunken)
{
	vec2 torn = vec2(texture(scum_noise, place / 47.0).r, texture(scum_noise, place.yx / 53.0).r);
	vec2 bent = place + (torn - 0.5) * 5.0;
	float patches = texture(scum_noise, bent / 150.0).r;
	float pieces = texture(scum_noise, bent / 45.0 + 0.3).r;
	float grain = texture(scum_noise, bent / 11.0).r;
	float height = patches * 0.5 + pieces * 0.3 + grain * 0.2;
	float cover = mix(scum_cover.x, scum_cover.y, smoothstep(0.5, 5.5, depth_below));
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

void fragment()
{
	if (has_sea && UV.y > 0.5 && is_sea(world.xz))
		discard; // sea.gdshader draws it

	float eye_distance = length(VERTEX);
	bool lake = UV2.x > 0.5 && UV2.y > 0.5;
	int look = clamp(int(UV2.x - 0.5), 0, 3);
	bool mirrors = lake && UV2.y > 1.5;
	vec2 tilt = ripple_tilt(world.xz, eye_distance);
	if (lake)
		tilt *= mirrors ? mirror_ripples : lake_ripples;
	NORMAL = facing_normal(normalize(surface + vec3(tilt.x, 0.0, tilt.y)), VIEW, VIEW_MATRIX);

	float thickness = max(thickness_at(SCREEN_UV, INV_PROJECTION_MATRIX, eye_distance), 0.0);
	vec3 clear;
	vec3 behind = see_through(lake ? vec4(COLOR.rgb, 0.0) : COLOR, SCREEN_UV, tilt,
			INV_PROJECTION_MATRIX, eye_distance, thickness, clear);

	float glow = UV.x * (0.6 + tilt.x + tilt.y);
	if (lake) {
		// Things in the water, such as reeds, are nearer to the surface than the ground.
		float below = depth_here();
		float seen = min(below, thickness * abs(dot(VIEW, VIEW_MATRIX[1].xyz)));
		float through = exp(-seen / lake_clear[look]);
		ALBEDO = lake_at(look, below) * (1.0 - through);
		EMISSION = behind * mix(lake_shallow[look], vec3(1.0), 0.6) * through;
	} else {
		float darker = UV2.y > 0.5 && UV.x < 0.5
				? mix(1.2, 0.5, smoothstep(0.0, 6.0, depth_here())) : 1.0;
		ALBEDO = tint * darker * (1.0 - clear);
		EMISSION = behind + tint * max(glow, 0.0);
	}
	ROUGHNESS = mix(0.08, 0.9, UV.x);
	SPECULAR = lake ? 0.12 : 0.25; // a lake's own colour shows more than the sky's
	if (mirrors) {
		SPECULAR = 0.5; // like real water
		RADIANCE = mirrored(VERTEX, reflect(-VIEW, NORMAL), PROJECTION_MATRIX,
				INV_PROJECTION_MATRIX);
		// A big lake keeps its own colour far away, where it would mirror little but the sky.
		if (look == 0)
			RADIANCE = vec4(mix(lake_middle[0] * 1.5, RADIANCE.rgb, RADIANCE.a),
					mix(0.65, 1.0, RADIANCE.a));
	}
	if (lake && look == 3) {
		float sunken;
		vec4 scum = scum_at(world.xz, depth_here(), sunken);
		ALBEDO = mix(mix(ALBEDO, scum_dark * 0.7, sunken), scum.rgb, scum.a);
		EMISSION *= (1.0 - sunken) * (1.0 - scum.a);
		ROUGHNESS = mix(ROUGHNESS, 0.85, scum.a);
		SPECULAR *= 1.0 - scum.a * 0.8;
	}
	ALPHA = smoothstep(0.0, 0.15, thickness); // no hard line along the shore
}

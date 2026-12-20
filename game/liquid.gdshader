// SPDX-License-Identifier: GPL-3.0-only
// Draws water and other liquids. COLOR is the liquid's colour, and its alpha how hard it is to see
// through. UV.x is how much it glows.
shader_type spatial;
render_mode cull_disabled;

uniform sampler2D waves : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D screen : hint_screen_texture, filter_linear, repeat_disable;
uniform sampler2D depth : hint_depth_texture, filter_nearest, repeat_disable;

uniform float wave_height : hint_range(0.0, 1.0) = 0.25;
uniform float murk : hint_range(0.0, 1.0) = 0.22; // how much of the light every metre takes
uniform float refraction : hint_range(0.0, 0.1) = 0.035;

varying vec3 world;
varying vec3 surface;
varying vec3 tint;

void vertex()
{
	world = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	surface = normalize(MODEL_NORMAL_MATRIX * NORMAL);
	tint = pow(COLOR.rgb, vec3(2.2));
}

vec2 wave(vec2 place)
{
	return texture(waves, place).xy * 2.0 - 1.0;
}

// How many metres of liquid lie between its surface and whatever is behind it there.
float thickness_at(vec2 uv, mat4 from_screen, float surface_distance)
{
	vec4 behind = from_screen * vec4(uv * 2.0 - 1.0, texture(depth, uv).r, 1.0);
	return length(behind.xyz / behind.w) - surface_distance;
}

void fragment()
{
	float distance_to_eye = length(VERTEX);

	// Two sets of small waves cross each other, over a slow swell. They calm down far away.
	vec2 tilt = wave(world.xz / 13.0 + TIME * vec2(0.03, 0.02))
			+ wave(world.zx / 8.0 + TIME * vec2(-0.02, 0.03)) * 0.7
			+ wave(world.xz / 70.0 + TIME * vec2(0.004, 0.002)) * 1.4;
	tilt *= wave_height / (1.0 + distance_to_eye / 120.0);

	vec3 normal = normalize(surface + vec3(tilt.x, 0.0, tilt.y));
	normal = (VIEW_MATRIX * vec4(normal, 0.0)).xyz;
	NORMAL = dot(normal, VIEW) < 0.0 ? -normal : normal;

	// Bend what lies behind, unless that would show something in front of the surface.
	float thickness = max(thickness_at(SCREEN_UV, INV_PROJECTION_MATRIX, distance_to_eye), 0.0);
	vec2 bent = SCREEN_UV + tilt * refraction * clamp(thickness / 3.0, 0.0, 1.0);
	float through = thickness_at(bent, INV_PROJECTION_MATRIX, distance_to_eye);
	if (through < 0.0) {
		bent = SCREEN_UV;
		through = thickness;
	}

	// The liquid swallows the colours it doesn't have first. Even shallow water keeps a little of
	// its own colour.
	vec3 hue = COLOR.rgb / max(max(COLOR.r, max(COLOR.g, COLOR.b)), 0.02);
	vec3 clear = exp(-(1.15 - hue) * murk * COLOR.a * through);
	clear = min(clear, vec3(1.0 - 0.4 * COLOR.a));

	float glow = UV.x * (0.6 + tilt.x + tilt.y);
	ALBEDO = tint * (1.0 - clear);
	EMISSION = textureLod(screen, bent, 0.0).rgb * clear + tint * max(glow, 0.0);
	ROUGHNESS = mix(0.08, 0.9, UV.x);
	SPECULAR = 0.25;
	ALPHA = smoothstep(0.0, 0.15, thickness); // no hard line along the shore
}

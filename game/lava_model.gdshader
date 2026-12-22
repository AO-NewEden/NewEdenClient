// SPDX-License-Identifier: GPL-3.0-only
// Draws models that have lava painted on them, such as streams down a mountain. Where the original
// picture shows lava, ours runs downhill in its place; the rock around it stays as it is.
shader_type spatial;

#include "res://lava_melt.gdshaderinc"

uniform sampler2D picture : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform float downhill_speed = 2.4; // metres a second, where it's steep

varying vec3 world;
varying vec3 facing;

void vertex()
{
	world = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	facing = MODEL_NORMAL_MATRIX * NORMAL;
}

void fragment()
{
	vec3 out_of = normalize(facing);
	if (out_of.y < 0.0)
		out_of = -out_of;
	// The map, or for steep sides the wall that they come closest to.
	vec2 still = world.xz;
	vec2 speed = out_of.xz * downhill_speed;
	vec2 sides = abs(out_of.xz);
	if (out_of.y < 0.4) {
		still = vec2(sides.x > sides.y ? world.z : world.x, world.y);
		speed = vec2(0.0, -downhill_speed);
	}
	speed += drift * out_of.y;

	float steep = length(out_of.xz);
	float hot = mix(pool_heat(still), 0.35 + 0.5 * noise(still / 60.0), smoothstep(0.15, 0.6, steep));
	float share = second_share(still);
	Melt melt;
	Melt second;
	if (share < 1.0)
		melt = melt_at(carried(still, speed, false), 0.0, 0.0, hot, -100.0);
	if (share > 0.0)
		second = melt_at(carried(still, speed, true), 0.0, 0.0, hot, -100.0);
	if (share >= 1.0)
		melt = second;
	else if (share > 0.0)
		melt = mix_melts(melt, second, share);

	// The picture's dark spots are crust, not rock. So look at how red it is over a wider part, in
	// sRGB as it was painted.
	vec3 rock = texture(picture, UV).rgb;
	vec3 wide = from_working(textureLod(picture, UV, max(textureQueryLod(picture, UV).y, 3.5)).rgb);
	float red = wide.r - max(wide.g, wide.b) * 1.4;
	float ragged = noise(still / 5.0) * 0.6 + noise(still / 1.6) * 0.4 - 0.5;
	float lava = smoothstep(0.06, 0.12, red + ragged * 0.09);

	ALBEDO = mix(rock, melt.crust, lava);
	EMISSION = melt.light * lava;
	ROUGHNESS = 0.85;
	SPECULAR = 0.3;
}

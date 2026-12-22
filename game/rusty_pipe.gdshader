// SPDX-License-Identifier: GPL-3.0-only
// Old steel pipes: dull, dirty metal that rust has eaten into, with a collar where two lengths are
// joined and rust that has run down from it. UV.x is how far around the pipe, from 0 to 1, and UV.y how far along
// it in metres, from its lower end.
shader_type spatial;

#include "res://working_colour.gdshaderinc"

uniform sampler2D rust_noise : filter_linear_mipmap_anisotropic, repeat_enable;
uniform float girth = 0.7; // metres around
uniform float joint_every = 2.3; // metres
uniform vec3 steel : source_color = vec3(0.58, 0.565, 0.53);
uniform vec3 dirt : source_color = vec3(0.24, 0.22, 0.19);
uniform vec3 dark_rust : source_color = vec3(0.27, 0.16, 0.10);
uniform vec3 bright_rust : source_color = vec3(0.56, 0.31, 0.15);

// Around the pipe, only whole numbers keep the two ends of the picture together.
float noise(float around, float along)
{
	return texture(rust_noise, vec2(around, along)).r;
}

void fragment()
{
	float around = UV.x;
	float along = UV.y;
	float grain = noise(around * 3.0, along * 3.0 / girth);
	float blots = noise(around, along / girth);
	float runs = noise(around * 2.0, along / 5.0);
	float stretch = noise(0.37, along / 9.0); // some lengths are worse than others

	// Above 0 is above the joint, in metres.
	float from_joint = (fract(along / joint_every) - 0.5) * joint_every;
	float soft = max(fwidth(along), 0.004);
	float collar = 1.0 - smoothstep(0.06 - soft, 0.06 + soft, abs(from_joint));
	float rim = 1.0 - smoothstep(0.0, 0.012 + soft, abs(abs(from_joint) - 0.066));
	float below = from_joint < 0.0 ? exp(from_joint / 0.35) : exp(-from_joint / 0.05);

	float rust = blots * 0.45 + runs * 0.4 + stretch * 0.3 + (grain - 0.5) * 0.35 - 0.05;
	rust += below * (runs * 0.35 + 0.04);
	float eaten = smoothstep(0.42, 0.6, rust);
	float bright = smoothstep(0.56, 0.78, rust + (grain - 0.5) * 0.4);

	// Dirt lies on the steel in smears and runs. It isn't metal, so nothing shines through it. Long
	// thin scratches are smoother than the steel around them.
	float smears = noise(around * 2.0 + 0.5, along * 0.8 / girth + 0.31);
	float grime = smoothstep(0.25, 0.65,smears * 0.6 + runs * 0.4 + (grain - 0.5) * 0.3);
	float scratches = smoothstep(0.62, 0.75, noise(around * 12.0, along * 0.9));

	vec3 color = steel * (0.85 + 0.3 * grain);
	color = mix(color, dirt, grime * 0.75);
	color = mix(color, dark_rust * (0.7 + 0.7 * grain), eaten);
	color = mix(color, bright_rust * (0.7 + 0.6 * blots), bright * 0.8);
	ALBEDO = working(color) * (1.0 - 0.6 * rim);

	// Rust is rough and stands out a little from the steel. The collar is a ring around the pipe.
	float height = grain * 0.002 * eaten + eaten * 0.0005 + collar * 0.01;
	vec3 right = dFdx(VERTEX);
	vec3 down = dFdy(VERTEX);
	vec3 slope_x = cross(down, NORMAL);
	vec3 slope_y = cross(NORMAL, right);
	float area = dot(right, slope_x);
	vec3 slope = sign(area) * (dFdx(height) * slope_x + dFdy(height) * slope_y);
	NORMAL = normalize(max(abs(area), 1e-9) * NORMAL - slope);

	METALLIC = (1.0 - grime * 0.6) * (1.0 - eaten);
	ROUGHNESS = mix(0.5 + 0.3 * grime + 0.12 * grain - 0.1 * scratches, 0.95, eaten);
	SPECULAR = 0.3; // of the dirt and the rust
}

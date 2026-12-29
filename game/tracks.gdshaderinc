// SPDX-License-Identifier: GPL-3.0-only
// The square follows the viewer. A width of zero leaves the snow untouched.
uniform float track_width = 0.0;
uniform vec2 track_corner;
uniform sampler2D track_map : source_color, filter_linear, repeat_disable, hint_default_black;

float snow_depth(vec2 uv)
{
	vec2 mark = textureLod(track_map, uv, 0.0).rg;
	return mark.r - mark.g;
}

void press_snow(vec2 place, float snow, mat3 view, inout vec3 white, inout vec3 normal)
{
	vec2 uv = (place - track_corner) / track_width;
	vec2 edge = min(uv, 1.0 - uv);
	float weight = smoothstep(0.0, 0.06, min(edge.x, edge.y));
	if (weight > 0.0) {
		float dent = snow_depth(uv) * weight;
		white *= mix(vec3(1.0), vec3(0.39, 0.48, 0.63), dent);

		// The surface falls towards the deeper texel.
		vec2 step_size = 1.0 / vec2(textureSize(track_map, 0));
		vec2 dx = vec2(step_size.x, 0.0);
		vec2 dz = vec2(0.0, step_size.y);
		float x = snow_depth(uv + dx) - snow_depth(uv - dx);
		float z = snow_depth(uv + dz) - snow_depth(uv - dz);
		normal = normalize(normal + view * vec3(x, 0.0, z) * (0.85 * snow * weight));
	}
}

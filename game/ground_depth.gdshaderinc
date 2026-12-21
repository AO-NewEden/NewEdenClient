// SPDX-License-Identifier: GPL-3.0-only
// How deep a liquid is above the ground. Needs cell_at() and cell_size from sea_map.gdshaderinc.

uniform sampler2D ground_heights : filter_nearest, repeat_disable; // one for each of its corners

// Down to the triangles that the ground is drawn with. Steepness is how much they rise for each metre.
float depth_and_slope(vec3 place, out float steepness)
{
	ivec2 last = textureSize(ground_heights, 0) - 1;
	vec2 cell = clamp(cell_at(place.xz), vec2(0.0), vec2(last) - 0.001);
	ivec2 corner = ivec2(cell);
	vec2 part = cell - vec2(corner);
	float east = texelFetch(ground_heights, corner + ivec2(1, 0), 0).r;
	float north = texelFetch(ground_heights, corner + ivec2(0, 1), 0).r;
	float height;
	if (part.x + part.y < 1.0) {
		float near = texelFetch(ground_heights, corner, 0).r;
		height = near + (east - near) * part.x + (north - near) * part.y;
		steepness = length(vec2(east - near, north - near)) / cell_size;
	} else {
		float far = texelFetch(ground_heights, corner + ivec2(1, 1), 0).r;
		height = far + (north - far) * (1.0 - part.x) + (east - far) * (1.0 - part.y);
		steepness = length(vec2(north - far, east - far)) / cell_size;
	}
	return max(place.y - height, 0.0);
}

float depth_below(vec3 place)
{
	float steepness;
	return depth_and_slope(place, steepness);
}

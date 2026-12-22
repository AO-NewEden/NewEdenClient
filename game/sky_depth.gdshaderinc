// SPDX-License-Identifier: GPL-3.0-only
// What covers a place from the sky: the sky-depth map that SkyDepth renders from straight above,
// like a shadow map for snowfall, as sky_height.gdshader draws it. It lies in Godot's own
// coordinates, sky_size metres square from sky_origin (x, z). SkyDepth sets these global
// parameters (project.godot declares them).

global uniform sampler2D sky_depth;
global uniform vec2 sky_origin;
global uniform float sky_size;

// The height of the highest object surface over a place, far below everything where none is or
// the place lies outside the map.
float sky_top(vec3 place)
{
	vec2 uv = (place.xz - sky_origin) / max(sky_size, 1.0);
	if (any(lessThan(uv, vec2(0.0))) || any(greaterThanEqual(uv, vec2(1.0))))
		return -1e9;
	ivec2 size = textureSize(sky_depth, 0);
	vec3 texel = texelFetch(sky_depth, ivec2(uv * vec2(size)), 0).rgb;
	return texel.b > 0.5 ? round(texel.r * 64.0) * 32.0 + texel.g * 32.0 - 1000.0 : -1e9;
}

// 1 where nothing lies more than leeway metres above a place, 0 under a roof.
float open_sky(vec3 place, float leeway)
{
	return step(sky_top(place), place.y + leeway);
}

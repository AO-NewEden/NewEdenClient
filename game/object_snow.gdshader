// SPDX-License-Identifier: GPL-3.0-only
// Snow on the faces of an object that point up, drawn over its own material as a second pass.
// Where the ground may have no snow, such as near lava, the objects have none either.
shader_type spatial;
render_mode blend_mix, depth_draw_never, cull_disabled;

// The object's own picture, for the alpha that cuts out leaves and the like.
uniform sampler2D albedo_texture : source_color, filter_linear_mipmap_anisotropic, hint_default_white;
uniform float alpha_cut = 0.0;
// How much snow each place can have, a texel for each snow_cell metres, as the ground's.
uniform sampler2D snow_cover : filter_linear, repeat_disable, hint_default_black;
uniform float snow_cell = 1.0;

varying vec3 world;

void vertex()
{
	world = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

void fragment()
{
	if (texture(albedo_texture, UV).a < alpha_cut)
		discard;
	// The map counts z towards the north, as the game does; a point stands for each texel.
	vec2 game = vec2(world.x, -world.z) / snow_cell;
	float cover = texture(snow_cover, (game + 0.5) / vec2(textureSize(snow_cover, 0))).r;
	// It slides off faces steeper than about 50 degrees.
	float up = (INV_VIEW_MATRIX * vec4(NORMAL, 0.0)).y;
	ALBEDO = vec3(0.8, 0.83, 0.88);
	ROUGHNESS = 0.8;
	SPECULAR = 0.4;
	ALPHA = smoothstep(0.6, 0.78, up) * cover;
}

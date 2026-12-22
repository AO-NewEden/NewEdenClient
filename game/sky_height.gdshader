// SPDX-License-Identifier: GPL-3.0-only
// Draws the solid parts and the leaves of objects into the sky-depth map, as sky_depth.gdshaderinc
// reads it: their height above -1000 m, in 32 m steps in red (a 64th each) and the rest of the step
// in green, with 1 in blue. Values stay between 0 and 1, so nothing on the way clips them. Only
// SkyDepth's camera, looking straight down, sees it.
shader_type spatial;
render_mode unshaded, cull_disabled, shadows_disabled, fog_disabled;

// For leaves: their picture, and how solid it must be to count. At 0, all of the surface counts.
uniform sampler2D picture : filter_linear_mipmap, hint_default_white;
uniform float alpha_cut = 0.0;

varying float height;

void vertex()
{
	height = (MODEL_MATRIX * vec4(VERTEX, 1.0)).y + 1000.0;
}

void fragment()
{
	if (alpha_cut > 0.0 && texture(picture, UV).a < alpha_cut)
		discard;
	float steps = height / 32.0;
	ALBEDO = vec3(floor(steps) / 64.0, fract(steps), 1.0);
}

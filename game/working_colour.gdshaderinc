// SPDX-License-Identifier: GPL-3.0-only
// Written by tools/colour from OpenColorIO's built-in configuration cg-config-v2.2.0_aces-v1.3_ocio-v2.4.
// The scene is lit in ACEScg. Colours written as sRGB pass through working() first;
// textures from the texture cache already are in it.
#ifndef WORKING_COLOUR
#define WORKING_COLOUR
const mat3 TO_WORKING = mat3(vec3(0.613097429, 0.070193723, 0.020615593), vec3(0.339523137, 0.916353881, 0.109569773), vec3(0.047379453, 0.013452399, 0.869814634));
const mat3 FROM_WORKING = mat3(vec3(1.705050945, -0.130256414, -0.024003357), vec3(-0.621792138, 1.140804768, -0.128968969), vec3(-0.083258875, -0.010548319, 1.152972341));
vec3 working(vec3 linear_srgb) {
	return TO_WORKING * linear_srgb;
}
// For shaders that mix what's on the screen with colours written as sRGB.
vec3 from_working(vec3 colour) {
	return FROM_WORKING * colour;
}
#endif

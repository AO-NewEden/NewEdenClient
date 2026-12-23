// SPDX-License-Identifier: GPL-3.0-only
// The compute shaders of FluidSurfaceEffect: simulated water drawn as a surface on the screen.
#pragma once

namespace neweden {

inline constexpr const char *FluidSurfaceCommon = R"glsl(#version 450
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

layout(set = 0, binding = 0, std140) uniform Camera
{
	mat4 view; // from Godot's world
	mat4 projection; // with Godot's depth correction, so its depth is the depth buffer's
	mat4 inverse_projection;
	vec2 size; // in pixels
	float radius; // of a particle, metres
	float most_pixels; // a particle covers across at most
	vec3 sky; // what the water mirrors, in the working space
	float blur; // metres the surface is smoothed over
} c;

// Where each particle is in the game's coordinates, and in w whether it flows.
layout(set = 0, binding = 1, std430) restrict readonly buffer Positions { vec4 positions[]; };
// The nearest water at each pixel, as the bits of its distance in metres; and how much water lies
// behind it, in millimetres.
layout(set = 0, binding = 2, r32ui) uniform restrict uimage2D nearest;
layout(set = 0, binding = 3, r32ui) uniform restrict uimage2D thickness;
layout(set = 0, binding = 4, r32f) uniform restrict image2D smooth_a;
layout(set = 0, binding = 5, r32f) uniform restrict image2D smooth_b;
layout(set = 0, binding = 6, rgba16f) uniform restrict image2D picture;
layout(set = 0, binding = 7, rgba16f) uniform restrict image2D behind;
layout(set = 0, binding = 8) uniform sampler2D scene_depth;
// How many particles' balls cover each pixel: one alone has flown off as spray.
layout(set = 0, binding = 9, r32ui) uniform restrict uimage2D coverage;
// How much mist lies in front of the scene at each pixel, in thousandths.
layout(set = 0, binding = 10, r32ui) uniform restrict uimage2D mist;

// Where a particle is on the screen, how far, and how many pixels its ball reaches; false if
// it isn't in front of the camera.
bool on_screen_at(uint i, out vec2 middle, out float distance, out float pixels_a_metre)
{
	vec3 game = positions[i].xyz;
	vec3 view = (c.view * vec4(game.x, game.y, -game.z, 1.0)).xyz;
	distance = -view.z;
	if (distance < c.radius)
		return false;
	vec4 clip = c.projection * vec4(view, 1.0);
	middle = (clip.xy / clip.w * 0.5 + 0.5) * c.size;
	pixels_a_metre = abs(c.projection[1][1]) * 0.5 * c.size.y / distance;
	return true;
}

bool inside(ivec2 pixel)
{
	return all(greaterThanEqual(pixel, ivec2(0))) && all(lessThan(pixel, ivec2(c.size)));
}

layout(push_constant, std430) uniform Settings
{
	uint count; // of particles
	uint across; // 1 to smooth across the screen, 0 down it
	uint unused_1;
	uint unused_2;
} s;

const float FAR = 1.0e9;

ivec2 pixel_of(uint i)
{
	return ivec2(int(i % uint(c.size.x)), int(i / uint(c.size.x)));
}

bool on_screen(uint i)
{
	return i < uint(c.size.x) * uint(c.size.y);
}

// How far the scene is at a pixel, in metres.
float scene_distance(ivec2 pixel)
{
	float depth = texelFetch(scene_depth, pixel, 0).r;
	vec2 ndc = (vec2(pixel) + 0.5) / c.size * 2.0 - 1.0;
	vec4 place = c.inverse_projection * vec4(ndc, depth, 1.0);
	return -place.z / place.w;
}

// The place in view space at a pixel, at a distance.
vec3 view_place(vec2 pixel, float distance)
{
	vec2 ndc = (pixel + 0.5) / c.size * 2.0 - 1.0;
	vec4 far = c.inverse_projection * vec4(ndc, 0.5, 1.0);
	vec3 ray = far.xyz / far.w;
	return ray * (distance / -ray.z);
}
)glsl";

inline constexpr const char *FluidSurfaceClear = R"glsl(
void main()
{
	uint i = gl_GlobalInvocationID.x;
	if (!on_screen(i))
		return;
	ivec2 pixel = pixel_of(i);
	imageStore(nearest, pixel, uvec4(floatBitsToUint(FAR)));
	imageStore(thickness, pixel, uvec4(0u));
	imageStore(mist, pixel, uvec4(0u));
	imageStore(coverage, pixel, uvec4(0u));
	imageStore(behind, pixel, imageLoad(picture, pixel));
}
)glsl";

// Counts the balls that cover each pixel.
inline constexpr const char *FluidSurfaceCover = R"glsl(
void main()
{
	uint i = gl_GlobalInvocationID.x;
	vec2 middle;
	float distance;
	float scale;
	if (i >= s.count || positions[i].w < 0.5 || !on_screen_at(i, middle, distance, scale))
		return;
	float pixels = min(c.radius * scale, c.most_pixels);
	int reach = int(ceil(pixels));
	for (int y = -reach; y <= reach; y++) {
		for (int x = -reach; x <= reach; x++) {
			ivec2 pixel = ivec2(middle) + ivec2(x, y);
			vec2 offset = (vec2(pixel) + 0.5 - middle) / max(pixels, 1e-3);
			if (inside(pixel) && dot(offset, offset) <= 1.0)
				imageAtomicAdd(coverage, pixel, 1u);
		}
	}
}
)glsl";

// Each flowing particle as a ball: the nearest point of it at each pixel it covers, and how thick
// it is there. Those that flew off on their own are mist instead: a soft puff, not a surface.
inline constexpr const char *FluidSurfaceSplat = R"glsl(
const float OVERLAP = 0.1; // of the balls' thickness that is water
const uint DROPLETS = 12u; // that a stray particle breaks up into
const float DROPLET = 0.03; // metres, each
const float SPREAD = 1.5; // how far around it they are, in its radius

float random_unit(uint x)
{
	x ^= x >> 16;
	x *= 0x7feb352du;
	x ^= x >> 15;
	x *= 0x846ca68bu;
	x ^= x >> 16;
	return float(x & 0xffffffu) / 16777216.0;
}

void main()
{
	uint i = gl_GlobalInvocationID.x;
	vec2 middle;
	float distance;
	float scale;
	if (i >= s.count || positions[i].w < 0.5 || !on_screen_at(i, middle, distance, scale))
		return;
	// Stray: no other ball covers its middle at all. It breaks up into fine droplets around it,
	// each a pixel or two, which move with it. Joe settled this mist (2026-12-23): keep it as is.
	ivec2 centre = clamp(ivec2(middle), ivec2(0), ivec2(c.size) - 1);
	if (imageLoad(coverage, centre).r <= 1u) {
		float drop = max(DROPLET * scale, 0.7);
		int reach = int(ceil(drop));
		for (uint d = 0u; d < DROPLETS; d++) {
			uint seed = i * 7919u + d * 104729u;
			vec2 around = vec2(random_unit(seed), random_unit(seed + 1u)) * 2.0 - 1.0;
			vec2 at = middle + around * c.radius * SPREAD * scale;
			for (int y = -reach; y <= reach; y++) {
				for (int x = -reach; x <= reach; x++) {
					ivec2 pixel = ivec2(at) + ivec2(x, y);
					if (!inside(pixel) || scene_distance(pixel) < distance)
						continue;
					vec2 offset = (vec2(pixel) + 0.5 - at) / drop;
					float weight = max(1.0 - dot(offset, offset), 0.0);
					if (weight > 0.0)
						imageAtomicAdd(mist, pixel, uint(weight * 1000.0));
				}
			}
		}
		return;
	}
	float pixels = min(c.radius * scale, c.most_pixels);
	int reach = int(ceil(pixels));
	for (int y = -reach; y <= reach; y++) {
		for (int x = -reach; x <= reach; x++) {
			ivec2 pixel = ivec2(middle) + ivec2(x, y);
			if (any(lessThan(pixel, ivec2(0))) || any(greaterThanEqual(pixel, ivec2(c.size))))
				continue;
			vec2 offset = (vec2(pixel) + 0.5 - middle) / max(pixels, 1e-3);
			float squared = dot(offset, offset);
			if (squared > 1.0)
				continue;
			// Flatter than a ball, so that overlapping ones leave no steps for the smoothing to
			// trip on; and a share of its thickness, as many overlap where the water is.
			float bulge = sqrt(1.0 - squared) * c.radius;
			imageAtomicMin(nearest, pixel, floatBitsToUint(distance - bulge * 0.3));
			imageAtomicAdd(thickness, pixel, uint(bulge * 2000.0 * OVERLAP));
		}
	}
}
)glsl";

// Evens out the distances, but not across an edge where they jump.
inline constexpr const char *FluidSurfaceSmooth = R"glsl(
float read(ivec2 pixel)
{
	if (s.across == 1u)
		return uintBitsToFloat(imageLoad(nearest, pixel).r);
	return imageLoad(smooth_a, pixel).r;
}

void main()
{
	uint i = gl_GlobalInvocationID.x;
	if (!on_screen(i))
		return;
	ivec2 pixel = pixel_of(i);
	float here = read(pixel);
	float result = here;
	if (here < FAR * 0.5) {
		ivec2 step = s.across == 1u ? ivec2(1, 0) : ivec2(0, 1);
		int reach = int(clamp(c.blur * abs(c.projection[1][1]) * 0.5 * c.size.y / here, 1.0, 24.0));
		float sum = 0.0;
		float weights = 0.0;
		for (int k = -reach; k <= reach; k++) {
			ivec2 other = clamp(pixel + step * k, ivec2(0), ivec2(c.size) - 1);
			float there = read(other);
			if (there > FAR * 0.5)
				continue;
			float near = float(k) / float(reach);
			float jump = (there - here) / c.blur;
			float weight = exp(-near * near * 2.0) * exp(-jump * jump);
			sum += there * weight;
			weights += weight;
		}
		result = sum / max(weights, 1e-6);
	}
	if (s.across == 1u)
		imageStore(smooth_a, pixel, vec4(result));
	else
		imageStore(smooth_b, pixel, vec4(result));
}
)glsl";

// The surface: what's behind bent through it and tinted by its thickness, and the sky mirrored
// more at a glancing angle.
inline constexpr const char *FluidSurfaceShade = R"glsl(
// How much of each colour a metre of water takes, in the working space: red most, blue least.
const vec3 WATER = vec3(0.45, 0.09, 0.06);

vec3 place_at(ivec2 pixel)
{
	pixel = clamp(pixel, ivec2(0), ivec2(c.size) - 1);
	return view_place(vec2(pixel), imageLoad(smooth_b, pixel).r);
}

void main()
{
	uint i = gl_GlobalInvocationID.x;
	if (!on_screen(i))
		return;
	ivec2 pixel = pixel_of(i);
	float distance = imageLoad(smooth_b, pixel).r;
	// It runs down the rock, which may stand a little in front of the fall's shape it follows.
	if (distance > FAR * 0.5 || scene_distance(pixel) + c.radius * 2.0 < distance)
		return;

	// The normal from the nearer neighbour on each side, so that edges don't bend it.
	vec3 here = place_at(pixel);
	vec3 right = place_at(pixel + ivec2(1, 0)) - here;
	vec3 left = here - place_at(pixel - ivec2(1, 0));
	vec3 down = place_at(pixel + ivec2(0, 1)) - here;
	vec3 up = here - place_at(pixel - ivec2(0, 1));
	vec3 dx = abs(right.z) < abs(left.z) ? right : left;
	vec3 dy = abs(down.z) < abs(up.z) ? down : up;
	vec3 normal = normalize(cross(dy, dx));
	if (normal.z < 0.0)
		normal = -normal;

	float deep = float(imageLoad(thickness, pixel).r) / 1000.0;
	vec2 bent = clamp(vec2(pixel) + normal.xy * 40.0 * min(deep, 1.0), vec2(0.0), c.size - 1.0);
	vec3 seen = imageLoad(behind, ivec2(bent)).rgb * exp(-WATER * deep);
	vec3 eye = normalize(-here);
	float fresnel = 0.02 + 0.98 * pow(1.0 - max(dot(normal, eye), 0.0), 5.0);
	vec3 colour = mix(seen, c.sky, fresnel);
	// Its edges thin out to nothing; the white is the mist's.
	float shown = smoothstep(0.0, 0.15, deep);
	vec4 scene = imageLoad(picture, pixel);
	imageStore(picture, pixel, vec4(mix(scene.rgb, colour, shown), scene.a));
}
)glsl";

// The droplets of what flew off on its own, white as the sky's light, over everything behind them.
inline constexpr const char *FluidSurfaceMist = R"glsl(
void main()
{
	uint i = gl_GlobalInvocationID.x;
	if (!on_screen(i))
		return;
	ivec2 pixel = pixel_of(i);
	float amount = float(imageLoad(mist, pixel).r) / 1000.0;
	if (amount <= 0.0)
		return;
	float cover = min(amount, 1.0) * 0.9;
	vec4 scene = imageLoad(picture, pixel);
	imageStore(picture, pixel, vec4(mix(scene.rgb, c.sky * 1.5, cover), scene.a));
}
)glsl";

} // namespace neweden

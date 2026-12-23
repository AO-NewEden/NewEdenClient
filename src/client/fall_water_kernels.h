// SPDX-License-Identifier: GPL-3.0-only
// The compute shaders of FallWater. The fluid simulation follows the 3D one of The Fluid Toy and
// Sebastian Lague's Fluid-Sim, see THIRD-PARTY-NOTICES.md.
#pragma once

namespace neweden {

// What every kernel shares: its settings, its buffers and the falls' shape.
inline constexpr const char *FallWaterCommon = R"glsl(#version 450
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

layout(push_constant, std430) uniform Settings
{
	uint count; // of particles, a power of two
	float dt; // seconds a step
	float gravity; // metres a second squared, downwards below 0
	float radius; // of the smoothing, metres
	float target_density;
	float pressure;
	float near_pressure;
	float viscosity;
	float damping; // of what bounces off a wall
	uint group_width; // for sorting
	uint group_height;
	uint step_index;
	vec2 way; // the fall runs in, x and z
	float drain_level; // a particle this low starts again at the lip
	float lip_speed; // metres a second, of the water over the lip
	uint profile_count;
	uint width_count;
	float cell_size; // of the ground
	uint grid_width;
	uint grid_height;
	uint frame;
	uint texture_side;
	float beyond; // metres along the way past which a particle starts again
	uint release; // how many waiting particles flow over the lip this step
	uint unused_1;
	uint unused_2;
	uint unused_3;
} s;

// Where each particle is, and in w whether it flows (1) or waits to be released (0).
layout(set = 0, binding = 0, std430) restrict buffer Positions { vec4 positions[]; };
layout(set = 0, binding = 1, std430) restrict buffer Predicted { vec4 predicted[]; };
layout(set = 0, binding = 2, std430) restrict buffer Velocities { vec4 velocities[]; };
layout(set = 0, binding = 3, std430) restrict buffer Densities { vec2 densities[]; };
// The particle, the hash of its cell and the key that hash sorts by.
layout(set = 0, binding = 4, std430) restrict buffer Entries { uvec4 entries[]; };
layout(set = 0, binding = 5, std430) restrict buffer Offsets { uint offsets[]; };
// Along the way, and the height there, from the lip down.
layout(set = 0, binding = 6, std430) restrict readonly buffer Profile { vec2 profile[]; };
// Along the way, and how far across its sides are.
layout(set = 0, binding = 7, std430) restrict readonly buffer Widths { vec4 widths[]; };
layout(set = 0, binding = 8, std430) restrict readonly buffer Heights { float heights[]; };
// Where each particle is, in Godot's coordinates, for drawing.
layout(set = 0, binding = 9, rgba32f) uniform restrict writeonly image2D shown;
// How many particles were released this step.
layout(set = 0, binding = 10, std430) restrict buffer Released { uint released; };

const float PI = 3.1415926;
// Waiting particles sort after all others, so that no neighbour search meets them.
const uint WAITING = 0xffffffffu;

bool flows(uint i)
{
	return positions[i].w > 0.5;
}

float spiky2(float d, float r)
{
	if (d >= r)
		return 0.0;
	float v = r - d;
	return v * v * 15.0 / (2.0 * PI * pow(r, 5.0));
}

float spiky3(float d, float r)
{
	if (d >= r)
		return 0.0;
	float v = r - d;
	return v * v * v * 15.0 / (PI * pow(r, 6.0));
}

float spiky2_slope(float d, float r)
{
	if (d > r)
		return 0.0;
	return -(r - d) * 15.0 / (pow(r, 5.0) * PI);
}

float spiky3_slope(float d, float r)
{
	if (d > r)
		return 0.0;
	float v = r - d;
	return -v * v * 45.0 / (pow(r, 6.0) * PI);
}

float poly6(float d, float r)
{
	if (d >= r)
		return 0.0;
	float v = r * r - d * d;
	return v * v * v * 315.0 / (64.0 * PI * pow(r, 9.0));
}

const ivec3 AROUND[27] = ivec3[27](
		ivec3(-1, -1, -1), ivec3(-1, -1, 0), ivec3(-1, -1, 1), ivec3(-1, 0, -1), ivec3(-1, 0, 0),
		ivec3(-1, 0, 1), ivec3(-1, 1, -1), ivec3(-1, 1, 0), ivec3(-1, 1, 1), ivec3(0, -1, -1),
		ivec3(0, -1, 0), ivec3(0, -1, 1), ivec3(0, 0, -1), ivec3(0, 0, 0), ivec3(0, 0, 1),
		ivec3(0, 1, -1), ivec3(0, 1, 0), ivec3(0, 1, 1), ivec3(1, -1, -1), ivec3(1, -1, 0),
		ivec3(1, -1, 1), ivec3(1, 0, -1), ivec3(1, 0, 0), ivec3(1, 0, 1), ivec3(1, 1, -1),
		ivec3(1, 1, 0), ivec3(1, 1, 1));

ivec3 cell_of(vec3 place)
{
	return ivec3(floor(place / s.radius));
}

uint hash_cell(ivec3 cell)
{
	uvec3 c = uvec3(cell);
	return c.x * 15823u + c.y * 9737333u + c.z * 440817757u;
}

uint key_of(uint hash)
{
	return hash % s.count;
}

uint random(uint x)
{
	x ^= x >> 16;
	x *= 0x7feb352du;
	x ^= x >> 15;
	x *= 0x846ca68bu;
	x ^= x >> 16;
	return x;
}

float random01(uint x)
{
	return float(random(x) & 0xffffffu) / 16777216.0;
}

vec2 across_way()
{
	return vec2(-s.way.y, s.way.x);
}

// The fall's height at a place along its way; level before its lip and beyond its foot.
float height_at(float along)
{
	if (along <= profile[0].x)
		return profile[0].y;
	for (uint i = 1u; i < s.profile_count; i++) {
		if (along < profile[i].x) {
			vec2 a = profile[i - 1u];
			vec2 b = profile[i];
			return mix(a.y, b.y, (along - a.x) / max(b.x - a.x, 1e-4));
		}
	}
	return profile[s.profile_count - 1u].y;
}

// Where its sides are across, at a place along its way.
vec2 width_at(float along)
{
	if (along <= widths[0].x)
		return widths[0].yz;
	for (uint i = 1u; i < s.width_count; i++) {
		if (along < widths[i].x) {
			vec4 a = widths[i - 1u];
			vec4 b = widths[i];
			return mix(a.yz, b.yz, (along - a.x) / max(b.x - a.x, 1e-4));
		}
	}
	return widths[s.width_count - 1u].yz;
}

float ground_point(int column, int row)
{
	column = clamp(column, 0, int(s.grid_width) - 1);
	row = clamp(row, 0, int(s.grid_height) - 1);
	return heights[row * int(s.grid_width) + column];
}

// The ground's height, on the triangles it's drawn with. Place is x and z in the game's coordinates.
float ground_at(vec2 place)
{
	vec2 cell = place / s.cell_size;
	ivec2 corner = ivec2(floor(cell));
	vec2 part = cell - vec2(corner);
	float east = ground_point(corner.x + 1, corner.y);
	float north = ground_point(corner.x, corner.y + 1);
	if (part.x + part.y < 1.0) {
		float near = ground_point(corner.x, corner.y);
		return near + (east - near) * part.x + (north - near) * part.y;
	}
	float far = ground_point(corner.x + 1, corner.y + 1);
	return far + (north - far) * (1.0 - part.x) + (east - far) * (1.0 - part.y);
}
)glsl";

// Particles that fell into the pool or ran off wait again; waiting ones flow over the lip at the
// fall's rate. Then gravity.
inline constexpr const char *FallWaterMove = R"glsl(
void release(uint i)
{
	uint seed = random(i * 9781u + s.frame * 6271u);
	vec2 lip = width_at(profile[0].x);
	float across = mix(lip.x, lip.y, random01(seed));
	float along = profile[0].x - 0.6 * random01(seed + 1u);
	float height = profile[0].y + 0.02 + 0.13 * random01(seed + 2u);
	vec2 place = s.way * along + across_way() * across;
	positions[i] = vec4(place.x, height, place.y, 1.0);
	velocities[i] = vec4(s.way.x * s.lip_speed, 0.0, s.way.y * s.lip_speed, 0.0);
}

void main()
{
	uint i = gl_GlobalInvocationID.x;
	if (i >= s.count)
		return;
	vec3 place = positions[i].xyz;
	if (flows(i) && (place.y < s.drain_level || dot(place.xz, s.way) > s.beyond))
		positions[i].w = 0.0;
	if (!flows(i)) {
		if (atomicAdd(released, 1u) >= s.release)
			return;
		release(i);
	}
	vec3 velocity = velocities[i].xyz + vec3(0.0, s.gravity * s.dt, 0.0);
	velocities[i] = vec4(velocity, 0.0);
	predicted[i] = vec4(positions[i].xyz + velocity / 120.0, 0.0);
}
)glsl";

inline constexpr const char *FallWaterHash = R"glsl(
void main()
{
	uint i = gl_GlobalInvocationID.x;
	if (i >= s.count)
		return;
	offsets[i] = s.count;
	if (!flows(i)) {
		entries[i] = uvec4(i, 0u, WAITING, 0u);
		return;
	}
	uint hash = hash_cell(cell_of(predicted[i].xyz));
	entries[i] = uvec4(i, hash, key_of(hash), 0u);
}
)glsl";

// One step of a bitonic merge sort of the entries by key.
inline constexpr const char *FallWaterSort = R"glsl(
void main()
{
	uint i = gl_GlobalInvocationID.x;
	uint h = i & (s.group_width - 1u);
	uint left = h + (s.group_height + 1u) * (i / s.group_width);
	uint step_size = s.step_index == 0u ? s.group_height - 2u * h : (s.group_height + 1u) / 2u;
	uint right = left + step_size;
	if (right >= s.count)
		return;
	if (entries[left].z > entries[right].z) {
		uvec4 swapped = entries[left];
		entries[left] = entries[right];
		entries[right] = swapped;
	}
}
)glsl";

// Where each key's entries begin in the sorted list.
inline constexpr const char *FallWaterOffsets = R"glsl(
void main()
{
	uint i = gl_GlobalInvocationID.x;
	if (i >= s.count)
		return;
	uint key = entries[i].z;
	uint previous = i == 0u ? s.count : entries[i - 1u].z;
	if (key != WAITING && key != previous)
		offsets[key] = i;
}
)glsl";

inline constexpr const char *FallWaterDensity = R"glsl(
void main()
{
	uint i = gl_GlobalInvocationID.x;
	if (i >= s.count || !flows(i))
		return;
	vec3 place = predicted[i].xyz;
	ivec3 cell = cell_of(place);
	float density = 0.0;
	float near_density = 0.0;
	for (int c = 0; c < 27; c++) {
		uint hash = hash_cell(cell + AROUND[c]);
		uint key = key_of(hash);
		for (uint e = offsets[key]; e < s.count; e++) {
			uvec4 entry = entries[e];
			if (entry.z != key)
				break;
			if (entry.y != hash)
				continue;
			vec3 offset = predicted[entry.x].xyz - place;
			float squared = dot(offset, offset);
			if (squared > s.radius * s.radius)
				continue;
			float d = sqrt(squared);
			density += spiky2(d, s.radius);
			near_density += spiky3(d, s.radius);
		}
	}
	densities[i] = vec2(density, near_density);
}
)glsl";

inline constexpr const char *FallWaterPressure = R"glsl(
void main()
{
	uint i = gl_GlobalInvocationID.x;
	if (i >= s.count || !flows(i))
		return;
	vec2 own = densities[i];
	float pressure = (own.x - s.target_density) * s.pressure;
	float near_pressure = own.y * s.near_pressure;
	vec3 place = predicted[i].xyz;
	ivec3 cell = cell_of(place);
	vec3 force = vec3(0.0);
	for (int c = 0; c < 27; c++) {
		uint hash = hash_cell(cell + AROUND[c]);
		uint key = key_of(hash);
		for (uint e = offsets[key]; e < s.count; e++) {
			uvec4 entry = entries[e];
			if (entry.z != key)
				break;
			if (entry.y != hash || entry.x == i)
				continue;
			vec3 offset = predicted[entry.x].xyz - place;
			float squared = dot(offset, offset);
			if (squared > s.radius * s.radius)
				continue;
			float d = sqrt(squared);
			vec3 direction = d > 0.0 ? offset / d : vec3(0.0, 1.0, 0.0);
			vec2 theirs = max(densities[entry.x], vec2(1e-6));
			float shared_pressure = (pressure + (theirs.x - s.target_density) * s.pressure) * 0.5;
			float shared_near = (near_pressure + theirs.y * s.near_pressure) * 0.5;
			force += direction * spiky2_slope(d, s.radius) * shared_pressure / theirs.x;
			force += direction * spiky3_slope(d, s.radius) * shared_near / theirs.y;
		}
	}
	velocities[i].xyz += force / max(own.x, 1e-6) * s.dt;
}
)glsl";

inline constexpr const char *FallWaterViscosity = R"glsl(
void main()
{
	uint i = gl_GlobalInvocationID.x;
	if (i >= s.count || !flows(i))
		return;
	vec3 place = predicted[i].xyz;
	vec3 velocity = velocities[i].xyz;
	ivec3 cell = cell_of(place);
	vec3 force = vec3(0.0);
	for (int c = 0; c < 27; c++) {
		uint hash = hash_cell(cell + AROUND[c]);
		uint key = key_of(hash);
		for (uint e = offsets[key]; e < s.count; e++) {
			uvec4 entry = entries[e];
			if (entry.z != key)
				break;
			if (entry.y != hash || entry.x == i)
				continue;
			vec3 offset = predicted[entry.x].xyz - place;
			float squared = dot(offset, offset);
			if (squared > s.radius * s.radius)
				continue;
			force += (velocities[entry.x].xyz - velocity) * poly6(sqrt(squared), s.radius);
		}
	}
	velocities[i].xyz += force * s.viscosity * s.dt;
}
)glsl";

// Moves each particle, keeps it between the fall's sides, on its face and above the ground, and
// shows where it is.
inline constexpr const char *FallWaterUpdate = R"glsl(
void main()
{
	uint i = gl_GlobalInvocationID.x;
	if (i >= s.count)
		return;
	if (i == 0u)
		released = 0u; // every Move has counted by now
	ivec2 texel = ivec2(int(i % s.texture_side), int(i / s.texture_side));
	if (!flows(i)) {
		imageStore(shown, texel, vec4(0.0, -100000.0, 0.0, 0.0)); // nowhere to be seen
		return;
	}
	vec3 velocity = velocities[i].xyz;
	vec3 place = positions[i].xyz + velocity * s.dt;

	vec2 side = across_way();
	float along = dot(place.xz, s.way);
	float across = dot(place.xz, side);
	// It never flows back past where it was released.
	float lip = profile[0].x - 0.6;
	if (along < lip) {
		along = lip;
		float back = dot(velocity.xz, s.way);
		if (back < 0.0)
			velocity.xz -= s.way * back * (1.0 + s.damping);
	}
	vec2 width = width_at(along);
	float sideways = dot(velocity.xz, side);
	if (across < width.x) {
		across = width.x;
		if (sideways < 0.0)
			velocity.xz -= side * sideways * (1.0 + s.damping);
	} else if (across > width.y) {
		across = width.y;
		if (sideways > 0.0)
			velocity.xz -= side * sideways * (1.0 + s.damping);
	}
	place.xz = s.way * along + side * across;

	// The fall's face stands in for the rock under it, down to its foot.
	if (along < profile[s.profile_count - 1u].x) {
		float height = height_at(along);
		float slope = (height_at(along + 0.25) - height_at(along - 0.25)) / 0.5;
		vec3 normal = normalize(vec3(-slope * s.way.x, 1.0, -slope * s.way.y));
		float under = (height - place.y) * normal.y;
		if (under > 0.0) {
			place += normal * under;
			float into = dot(velocity, normal);
			if (into < 0.0)
				velocity -= normal * into * (1.0 + s.damping);
		}
	}
	float ground = ground_at(place.xz);
	if (place.y < ground) {
		place.y = ground;
		if (velocity.y < 0.0)
			velocity.y *= -s.damping;
	}

	positions[i] = vec4(place, 1.0);
	velocities[i] = vec4(velocity, 0.0);
	imageStore(shown, texel, vec4(place.x, place.y, -place.z, 1.0));
}
)glsl";

} // namespace neweden

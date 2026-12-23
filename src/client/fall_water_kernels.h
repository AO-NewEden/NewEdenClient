// SPDX-License-Identifier: GPL-3.0-only
// The compute shaders of FallWater: a Position Based Material Point Method (Chris Lewin, EA SEED,
// 2024) for liquid, after EA's pbmpm and Breakpoint's 3D port of it (see THIRD-PARTY-NOTICES.md).
// Each iteration, GridUpdate turns the grid's momentum into displacement and keeps it out of the
// ground and inside the fall's sides; Particles gathers it back (G2P), solves each particle's
// liquid constraint and scatters it again (P2G), in fixed point with integer atomics. The water is
// drawn from the grid, never from the particles.
#pragma once

namespace neweden {

// What every kernel shares: its settings, its buffers and the falls' shape.
inline constexpr const char *FallWaterCommon = R"glsl(#version 450
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

// Single numbers, so that they pack as the client's do.
layout(push_constant, std430) uniform Settings
{
	uint count; // of particles
	float dt; // seconds a step
	uint iteration; // of this step's
	uint iterations;
	uint frame; // steps so far
	uint profile_count;
	uint width_count;
	float ground_cell; // metres between the ground's points
	uint ground_width;
	uint ground_height;
	float way_x; // the fall runs in, x and z
	float way_z;
	float drain_level; // a particle this low starts again in the lake
	float lip_speed; // metres a second, of the lake's water coming in
	float lake; // metres of the lake above the lip, and of the river below the foot, it holds
	float beyond; // metres along the way past which a particle starts again
	float corner_x; // of the grid's box, in the game's coordinates
	float corner_y;
	float corner_z;
	float cell; // metres between the grid's nodes
	uint grid_x; // nodes
	uint grid_y;
	uint grid_z;
	uint flip; // 0: reads grid A and scatters into B; 1: the other way round
	float relaxation; // of the liquid's volume
	float viscosity;
	float map_cell; // metres between the density map's points
	uint map_x;
	uint map_y;
	uint map_z;
	float pool; // the level of the pool it falls into
	uint quota; // of particles that come in over the lip this step: the lake's steady flow
} s;

// Where each particle is in the game's coordinates, and in w whether it flows (1) or waits (0).
layout(set = 0, binding = 0, std430) restrict buffer Positions { vec4 positions[]; };
// Its displacement this step, in cells, and in w its liquid density (1 at rest).
layout(set = 0, binding = 1, std430) restrict buffer Motions { vec4 motions[]; };
// Its deformation displacement, a 3 x 3 matrix, as three columns.
layout(set = 0, binding = 2, std430) restrict buffer Deformations { vec4 deformations[]; };
// Each node's momentum x, y, z, mass and volume, in fixed point.
layout(set = 0, binding = 3, std430) restrict buffer GridA { int grid_a[]; };
layout(set = 0, binding = 4, std430) restrict buffer GridB { int grid_b[]; };
// Each node's displacement in cells after the grid update, and in w its volume.
layout(set = 0, binding = 5, std430) restrict buffer Nodes { vec4 nodes[]; };
// Along the way, and the height there, from the lip down.
layout(set = 0, binding = 6, std430) restrict readonly buffer Profile { vec2 profile[]; };
// Along the way, and how far across its sides are.
layout(set = 0, binding = 7, std430) restrict readonly buffer Widths { vec4 widths[]; };
layout(set = 0, binding = 8, std430) restrict readonly buffer Heights { float heights[]; };
// The water's volume at points in the grid's box, for drawing.
// r: its volume; g: how fast it runs, metres a second.
layout(set = 0, binding = 9, rg16f) uniform restrict image3D density_map;
// Each node's volume for drawing, see FallWaterStretch.
layout(set = 0, binding = 10, std430) restrict buffer Drawn { float drawn[]; };
// How many waiting particles have asked to come in over the lip this step.
layout(set = 0, binding = 11, std430) restrict buffer Entered { uint entered; };

const float GRAVITY = 9.81;
const float FIXED = 1.0e6; // fixed point: millionths
const float PER_CELL = 8.0; // particles in a cell of water at rest
const float FRICTION = 0.05; // of the ground, on what slides along it
const float GUARD = 2.0; // cells at the grid's edge no particle reaches, so that its stencil fits

int encode(float x)
{
	return int(round(x * FIXED));
}

float decode(int x)
{
	return float(x) / FIXED;
}

vec3 corner()
{
	return vec3(s.corner_x, s.corner_y, s.corner_z);
}

vec2 way()
{
	return vec2(s.way_x, s.way_z);
}

vec2 across_way()
{
	return vec2(-s.way_z, s.way_x);
}

uvec3 grid_size()
{
	return uvec3(s.grid_x, s.grid_y, s.grid_z);
}

// In cells, with each node at the middle of its cell.
vec3 to_cells(vec3 game)
{
	return (game - corner()) / s.cell;
}

vec3 to_game(vec3 cells)
{
	return corner() + cells * s.cell;
}

uint node_index(ivec3 node)
{
	return (uint(node.z) * s.grid_y + uint(node.y)) * s.grid_x + uint(node.x);
}

bool node_inside(ivec3 node)
{
	return all(greaterThanEqual(node, ivec3(0))) && all(lessThan(node, ivec3(grid_size())));
}

// Quadratic B-spline weights of the 3 x 3 x 3 nodes around a place in cells, from the first.
void weights_at(vec3 p, out vec3 w[3], out ivec3 first)
{
	vec3 low = floor(p);
	vec3 f = p - low - 0.5;
	w[0] = 0.5 * (0.5 - f) * (0.5 - f);
	w[1] = 0.75 - f * f;
	w[2] = 0.5 * (0.5 + f) * (0.5 + f);
	first = ivec3(low) - 1;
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
	column = clamp(column, 0, int(s.ground_width) - 1);
	row = clamp(row, 0, int(s.ground_height) - 1);
	return heights[row * int(s.ground_width) + column];
}

// The ground's height, on the triangles it's drawn with. Place is x and z in the game's coordinates.
float ground_at(vec2 place)
{
	vec2 cell = place / s.ground_cell;
	ivec2 low = ivec2(floor(cell));
	vec2 part = cell - vec2(low);
	float east = ground_point(low.x + 1, low.y);
	float north = ground_point(low.x, low.y + 1);
	if (part.x + part.y < 1.0) {
		float near = ground_point(low.x, low.y);
		return near + (east - near) * part.x + (north - near) * part.y;
	}
	float far = ground_point(low.x + 1, low.y + 1);
	return far + (north - far) * (1.0 - part.x) + (east - far) * (1.0 - part.y);
}

vec3 ground_normal(vec2 place)
{
	const float e = 0.25;
	float dx = ground_at(place + vec2(e, 0.0)) - ground_at(place - vec2(e, 0.0));
	float dz = ground_at(place + vec2(0.0, e)) - ground_at(place - vec2(0.0, e));
	return normalize(vec3(-dx, 2.0 * e, -dz));
}

// Keeps a displacement in cells, from a place in the game's coordinates, from taking it into the
// ground, out through the fall's sides or back past the lake's end; what slides along the ground
// slows a little.
vec3 keep_in(vec3 game, vec3 d)
{
	vec3 to = game + d * s.cell;
	float ground = ground_at(to.xz);
	if (to.y < ground) {
		vec3 n = ground_normal(to.xz);
		float inwards = dot(d, n);
		if (inwards < 0.0) {
			d -= n * inwards;
			d -= (d - n * dot(d, n)) * FRICTION;
		}
	}
	float along = dot(to.xz, way());
	float lake_end = profile[0].x - s.lake;
	if (along < lake_end) {
		float back = dot(d.xz, way());
		if (back < 0.0)
			d.xz -= way() * back;
	}
	// No walls at its sides: the ground holds it in, and it frays where it spreads out.
	// Nothing reaches the grid's edge.
	vec3 cells = to_cells(to);
	vec3 held = clamp(cells, vec3(GUARD), vec3(grid_size()) - GUARD);
	if (held.x != cells.x)
		d.x = 0.0;
	if (held.y != cells.y)
		d.y = 0.0;
	if (held.z != cells.z)
		d.z = 0.0;
	return d;
}

// The water's volume: above the ground and below the water's top, which is the lake's level before
// the lip, the fall's profile down its face and the river's level beyond its foot; between the
// fall's sides; from s.lake before the lip to s.lake beyond the foot.
bool in_volume(vec3 place)
{
	float along = dot(place.xz, way());
	if (along < profile[0].x - s.lake || along > profile[s.profile_count - 1u].x + s.lake)
		return false;
	vec2 sides = width_at(along);
	float across = dot(place.xz, across_way());
	if (across < sides.x || across > sides.y)
		return false;
	return place.y > ground_at(place.xz) && place.y <= height_at(along);
}

// How full of water the grid is at a place in the game's coordinates: 1 where it's at rest.
float fullness(vec3 game)
{
	ivec3 node = ivec3(floor(to_cells(game)));
	return node_inside(node) ? nodes[node_index(node)].w : 0.0;
}
)glsl";

// Each node: what the particles scattered into it last, as displacement, kept out of the ground and
// in the fall; and the grid the particles scatter into next, emptied.
inline constexpr const char *FallWaterGridUpdate = R"glsl(
const float LEAST_MASS = 1e-5; // of a particle's, that a node needs to have a displacement
int grid_read(uint at)
{
	return s.flip == 0u ? grid_a[at] : grid_b[at];
}

void grid_empty(uint at)
{
	if (s.flip == 0u)
		grid_b[at] = 0;
	else
		grid_a[at] = 0;
}

void main()
{
	uint i = gl_GlobalInvocationID.x;
	uvec3 size = grid_size();
	if (i >= size.x * size.y * size.z)
		return;
	if (i == 0u && s.iteration == 0u)
		entered = 0u; // a new step: none has come in yet
	uint at = i * 5u;
	vec3 d = vec3(decode(grid_read(at)), decode(grid_read(at + 1u)), decode(grid_read(at + 2u)));
	float mass = decode(grid_read(at + 3u));
	float volume = decode(grid_read(at + 4u));
	for (uint k = 0u; k < 5u; k++)
		grid_empty(at + k);
	// A node that holds almost no water has no displacement of its own: its momentum and mass are
	// both rounded to millionths, and dividing one trace by another gives nonsense.
	d = mass < LEAST_MASS ? vec3(0.0) : d / mass;
	ivec3 node = ivec3(i % size.x, (i / size.x) % size.y, i / (size.x * size.y));
	vec3 game = to_game(vec3(node) + 0.5);
	// The lake feeds the fall: its water runs towards the lip at least as fast as it comes in.
	if (mass >= LEAST_MASS && dot(game.xz, way()) < profile[0].x) {
		float towards = dot(d.xz, way());
		float least = s.lip_speed * s.dt / s.cell;
		if (towards < least)
			d.xz += way() * (least - towards);
	}
	d = keep_in(game, d);
	nodes[i] = vec4(d, volume);
}
)glsl";

// Each particle: from the second iteration on, its displacement and deformation from the grid
// (G2P); on the last it moves, falls and starts again in the lake once it has run through. Then
// its liquid constraint, and it scatters into the next grid (P2G).
inline constexpr const char *FallWaterParticles = R"glsl(
const float SINKING = 0.1; // the chance a step that a particle under the pool's surface drains
const float SPRAY = 0.1; // of the water at rest around it, below which a particle is spray
const float STILL_SPEED = 0.5; // metres a second: water this slow has come to rest
void grid_add(uint at, int value)
{
	if (s.flip == 0u)
		atomicAdd(grid_b[at], value);
	else
		atomicAdd(grid_a[at], value);
}

// Puts a waiting particle somewhere in the volume between from and to along the way, where the
// water isn't already full unless crowded is allowed; false if none of the tries found room.
bool put(uint i, float from, float to, bool crowded)
{
	for (uint k = 0u; k < 16u; k++) {
		uint seed = random(i * 9781u + s.frame * 6271u + k * 104729u);
		float along = mix(from, to, random01(seed));
		vec2 sides = width_at(along);
		float across = mix(sides.x, sides.y, random01(seed + 1u));
		vec2 at = way() * along + across_way() * across;
		float bed = max(ground_at(at), s.drain_level);
		vec3 place = vec3(at.x, mix(bed, height_at(along), random01(seed + 2u)), at.y);
		if (in_volume(place) && (crowded || fullness(place) < 0.8)) {
			positions[i] = vec4(place, 1.0);
			vec2 flow = way() * s.lip_speed * s.dt / s.cell;
			motions[i] = vec4(flow.x, 0.0, flow.y, 1.0);
			for (uint c = 0u; c < 3u; c++)
				deformations[i * 3u + c] = vec4(0.0);
			return true;
		}
	}
	return false;
}

// Puts a particle where steady water would be: it left the lip some time ago, at a random depth and
// place across it, at the lake's speed, and has fallen freely since, sliding down the ground where
// it meets it. Times are spread evenly, as the water passes in a steady flow, so more of it is
// near the lip, where it's slow.
void already_falling(uint i)
{
	uint seed = random(i * 7727u + 31u);
	float height = profile[0].y - s.pool;
	float time = sqrt(2.0 * max(height, 0.0) / GRAVITY) * random01(seed);
	float lip = profile[0].x;
	vec2 sides = width_at(lip);
	float across = mix(sides.x, sides.y, random01(seed + 1u));
	vec2 start = way() * lip + across_way() * across;
	float bed = ground_at(start);
	float top = mix(bed, profile[0].y, random01(seed + 2u));
	float along = lip + s.lip_speed * time;
	vec2 at = way() * along + across_way() * across;
	float y = max(top - 0.5 * GRAVITY * time * time, ground_at(at));
	positions[i] = vec4(at.x, y, at.y, 1.0);
	vec3 velocity = vec3(way().x * s.lip_speed, -GRAVITY * time, way().y * s.lip_speed);
	motions[i] = vec4(velocity * s.dt / s.cell, 1.0);
	for (uint c = 0u; c < 3u; c++)
		deformations[i * 3u + c] = vec4(0.0);
}

void main()
{
	uint i = gl_GlobalInvocationID.x;
	if (i >= s.count)
		return;
	bool last = s.iteration + 1u == s.iterations;
	float lake_end = profile[0].x - s.lake;
	if (positions[i].w < 0.5) {
		// On the first step the water is already flowing when the playfield appears: the first
		// s.quota of the particles (the fall's share of the volume) are on their way down, and the
		// rest fill the river above the lip, from its bed to its level, running towards the lip.
		if (s.frame <= 1u) {
			if (last && i < s.quota)
				already_falling(i);
			else if (last)
				put(i, lake_end, profile[0].x, true);
			return;
		}
		// Drained: back into the river above the lip wherever it isn't full, as the river upstream
		// keeps it at its plane's level, so that its whole depth runs over the lip with its push.
		if (last)
			put(i, lake_end, profile[0].x - s.cell, false);
		return;
	}
	vec3 game = positions[i].xyz;
	vec3 p = to_cells(game);
	vec4 motion = motions[i];
	vec3 d = motion.xyz;
	float liquid = motion.w;
	mat3 deformation = mat3(deformations[i * 3u].xyz, deformations[i * 3u + 1u].xyz,
			deformations[i * 3u + 2u].xyz);
	vec3 w[3];
	ivec3 first;
	weights_at(p, w, first);
	// How much water is around it, from the grid: little, and it has broken away from the body, as
	// spray (as Ihmsen et al. tell spray by its few neighbours). Its w says so, for the mist.
	float volume = 1.0;

	if (s.iteration != 0u) {
		mat3 b = mat3(0.0);
		vec3 gathered = vec3(0.0);
		volume = 0.0;
		for (int x = 0; x < 3; x++) {
			for (int y = 0; y < 3; y++) {
				for (int z = 0; z < 3; z++) {
					ivec3 node = first + ivec3(x, y, z);
					vec4 value = nodes[node_index(node)];
					float weight = w[x].x * w[y].y * w[z].z;
					vec3 weighted = weight * value.xyz;
					b += outerProduct(weighted, vec3(node) - p + 0.5);
					gathered += weighted;
					volume += weight * value.w;
				}
			}
		}
		// Packed tighter than at rest: its density follows, so that it pushes apart again.
		float packing = 1.0 / max(volume, 1e-6);
		if (packing < 1.0)
			liquid = mix(liquid, packing, 0.1);
		deformation = b * 4.0;
		d = gathered;

		if (last) {
			liquid *= deformation[0][0] + deformation[1][1] + deformation[2][2] + 1.0;
			liquid = max(liquid, 0.05);
			p += d;
			game = to_game(p);
			d.y -= GRAVITY * s.dt * s.dt / s.cell;
			// Ran out through the river or drained: it waits to come back in at the lake. Under
			// the pool's surface it drains a little at a time, so that a layer stays there for
			// the fall to meet and the rest goes back to the lake.
			// Water that has come to rest above it, in a hollow, drains the same way: otherwise the
			// hollow keeps it for good, and the lake runs dry.
			bool still = length(d) * s.cell / s.dt < STILL_SPEED;
			bool sunk = (game.y < s.pool || still)
					&& random01(random(i * 7919u + s.frame * 104729u)) < SINKING;
			if (sunk || game.y < s.drain_level || dot(game.xz, way()) > s.beyond) {
				positions[i].w = 0.0;
				return;
			}
			// Out of the ground, and not back past the lake's end; nothing holds it at the sides.
			float ground = ground_at(game.xz);
			if (game.y < ground)
				game.y = ground;
			float along = max(dot(game.xz, way()), lake_end);
			float across = dot(game.xz, across_way());
			game.xz = way() * along + across_way() * across;
			d = keep_in(game, d);
			p = clamp(to_cells(game), vec3(GUARD), vec3(grid_size()) - GUARD);
			game = to_game(p);
			weights_at(p, w, first);
		}
	}

	// The liquid's constraint: no shear (its viscosity) and, where it's packed tighter than at rest,
	// its density back to 1. Water that has spread out isn't pulled back together: it has no
	// tension, so a falling sheet thins out as it speeds up instead of clumping into blobs with
	// holes between them.
	deformation += s.viscosity * 0.5 * -(deformation + transpose(deformation));
	float alpha = 0.5 * (1.0 / min(liquid, 1.0)
			- (deformation[0][0] + deformation[1][1] + deformation[2][2]) - 1.0);
	deformation += s.relaxation * alpha * mat3(1.0);

	positions[i] = vec4(game, volume < SPRAY ? 2.0 : 1.0);
	motions[i] = vec4(d, liquid);
	for (uint c = 0u; c < 3u; c++)
		deformations[i * 3u + c] = vec4(deformation[c], 0.0);

	for (int x = 0; x < 3; x++) {
		for (int y = 0; y < 3; y++) {
			for (int z = 0; z < 3; z++) {
				ivec3 node = first + ivec3(x, y, z);
				float weight = w[x].x * w[y].y * w[z].z;
				vec3 momentum = weight * (d + deformation * (vec3(node) - p + 0.5));
				uint at = node_index(node) * 5u;
				grid_add(at, encode(momentum.x));
				grid_add(at + 1u, encode(momentum.y));
				grid_add(at + 2u, encode(momentum.z));
				grid_add(at + 3u, encode(weight));
				grid_add(at + 4u, encode(weight / PER_CELL));
			}
		}
	}
}
)glsl";

// Each node's volume for drawing: the most water found along the way it moves, as far as it moves
// in StepsAlong steps and at most SPAN_CELLS. Water falling fast stretches out along its way into
// rows with gaps between them; this closes them. Slow water, such as the lake's, stays as it is.
inline constexpr const char *FallWaterStretch = R"glsl(
const float STEPS_ALONG = 12.0;
const float SPAN_CELLS = 2.0;
const float THIN_BOOST = 6.0;

// The grid's volume at a place in cells, trilinear between the nodes.
float volume_at(vec3 p)
{
	vec3 low = floor(p - 0.5);
	vec3 f = p - 0.5 - low;
	float sum = 0.0;
	for (int x = 0; x < 2; x++) {
		for (int y = 0; y < 2; y++) {
			for (int z = 0; z < 2; z++) {
				ivec3 node = ivec3(low) + ivec3(x, y, z);
				vec3 w = mix(1.0 - f, f, vec3(x, y, z));
				if (node_inside(node))
					sum += w.x * w.y * w.z * nodes[node_index(node)].w;
			}
		}
	}
	return sum;
}

void main()
{
	uint i = gl_GlobalInvocationID.x;
	uvec3 size = grid_size();
	if (i >= size.x * size.y * size.z)
		return;
	ivec3 node = ivec3(i % size.x, (i / size.x) % size.y, i / (size.x * size.y));
	vec4 own = nodes[i];
	float moved = length(own.xyz);
	float span = min(moved * STEPS_ALONG, SPAN_CELLS);
	float most = own.w;
	if (span > 0.1) {
		vec3 along = own.xyz / moved;
		vec3 middle = vec3(node) + 0.5;
		for (int k = -2; k <= 2; k++)
			most = max(most, volume_at(middle + along * span * float(k) / 2.0));
		// Falling water thins out far below its volume at rest and is still water: the faster
		// it moves, the more of its volume is drawn, up to THIN_BOOST times. Still water, and the
		// lake, keep their level.
		most = min(most * mix(1.0, THIN_BOOST, span / SPAN_CELLS), 1.0);
	}
	drawn[i] = most;
}
)glsl";

// The water's volume at each point of the density map, from the grid's nodes with the same
// B-spline weights the particles use: a smooth field the drawing finds the surface in. Only the
// particles' water is in it: the lake above the lip is the lake's own plane.
inline constexpr const char *FallWaterDensityMap = R"glsl(
const float FADE = 0.85; // of the water drawn last frame that's still drawn where it has gone

void main()
{
	uint i = gl_GlobalInvocationID.x;
	uvec3 size = uvec3(s.map_x, s.map_y, s.map_z);
	if (i >= size.x * size.y * size.z)
		return;
	uvec3 point = uvec3(i % size.x, (i / size.x) % size.y, i / (size.x * size.y));
	vec3 game = corner() + (vec3(point) + 0.5) * s.map_cell;
	vec3 w[3];
	ivec3 first;
	weights_at(to_cells(game), w, first);
	float volume = 0.0;
	vec3 moved = vec3(0.0);
	for (int x = 0; x < 3; x++) {
		for (int y = 0; y < 3; y++) {
			for (int z = 0; z < 3; z++) {
				ivec3 node = first + ivec3(x, y, z);
				if (node_inside(node)) {
					float weight = w[x].x * w[y].y * w[z].z;
					volume += weight * drawn[node_index(node)];
					moved += weight * nodes[node_index(node)].xyz;
				}
			}
		}
	}
	// How fast it runs, metres a second: its foam comes from that.
	float speed = length(moved) * s.cell / s.dt;
	// Where the water has just gone, it fades over a few frames instead of vanishing at once, so
	// that a gap open for a moment doesn't flash through to the rock behind.
	vec2 before = imageLoad(density_map, ivec3(point)).rg;
	volume = max(volume, before.r / 630.0 * FADE);
	speed = max(speed, before.g * FADE);
	// In Lague's units, whose rest density is 630, so that the drawing's levels stay as they are.
	imageStore(density_map, ivec3(point), vec4(volume * 630.0, speed, 0.0, 0.0));
}
)glsl";

} // namespace neweden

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
	uint strips; // of the lip
	uint serial; // of the first particle that comes in this step, counted from the start
	float ground_cell; // metres between the ground's points
	uint ground_width;
	uint ground_height;
	float way_x; // the fall runs in, x and z
	float way_z;
	float drain_level; // a particle this low waits to come in again
	float lip; // where it is along the way
	float inlet; // metres before the lip that the river's water comes in at
	float beyond; // metres along the way past which a particle waits to come in again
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
	uint quota; // of particles that come in this step: the river's steady flow
} s;

// Where each particle is in the game's coordinates, and in w whether it flows (1, or 2 as spray) or
// waits (0). After them come the pieces of mist (FallWaterMist), whose w is 3 or more in the air.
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
// The river's water where it comes to the lip, strip by strip from left to right. Of each: where its
// middle is across the way, its water's level and depth, and what part of all the water comes in up
// to its right side; then how fast it runs, along the way and across it, how wide the strip is, and
// the seconds between two particles, which are the same for all strips.
struct Strip
{
	vec4 water;
	vec4 flow;
};
layout(set = 0, binding = 6, std430) restrict readonly buffer Lip { Strip lip[]; };
layout(set = 0, binding = 7, std430) restrict readonly buffer Heights { float heights[]; };
// The water's volume at points in the grid's box, for drawing.
// r: its volume; g: how fast it runs, metres a second.
layout(set = 0, binding = 8, rg16f) uniform restrict image3D density_map;
// Each node's volume for drawing, see FallWaterStretch.
layout(set = 0, binding = 9, std430) restrict buffer Drawn { float drawn[]; };
// How many waiting particles have asked to come in this step, and how many had in the last.
layout(set = 0, binding = 10, std430) restrict buffer Entered
{
	uint entered;
	uint waiting;
};

const float GRAVITY = 9.81;
const float FIXED = 1.0e6; // fixed point: millionths
const float PER_CELL = 8.0; // particles in a cell of water at rest
// Of the ground, on what slides along it: a part of its speed for each metre it slides. The rivers'
// own, Manning's for water a metre deep: 9.81 * 0.13 * 0.13.
const float FRICTION = 0.166;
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

// How fast the river's water runs at a place across the lip, along the way and across it. Where it
// stands beside the lip, water still creeps on, so that none that gets there stays for good.
vec2 river_speed(float across)
{
	const float CREEP = 0.1; // metres a second
	float at = clamp((across - lip[0].water.x) / lip[0].flow.z, 0.0, float(s.strips - 1u));
	uint low = uint(at);
	vec2 speed = mix(lip[low].flow.xy, lip[min(low + 1u, s.strips - 1u)].flow.xy, at - float(low));
	return vec2(max(speed.x, CREEP), speed.y);
}

// The place across in the river's own width at the lip: up to there its banks hold it in, and beside
// it is rock, which the water would come out on top of.
float in_banks(float across)
{
	return clamp(across, lip[0].water.x, lip[s.strips - 1u].water.x);
}

// A speed along the way and across it, as a displacement in cells.
vec3 displacement(vec2 speed)
{
	vec2 to = (way() * speed.x + across_way() * speed.y) * s.dt / s.cell;
	return vec3(to.x, 0.0, to.y);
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
// ground or back past where the river's water comes in; what slides along the ground slows a little.
vec3 keep_in(vec3 game, vec3 d)
{
	vec3 to = game + d * s.cell;
	float ground = ground_at(to.xz);
	if (to.y < ground) {
		vec3 n = ground_normal(to.xz);
		float inwards = dot(d, n);
		if (inwards < 0.0) {
			d -= n * inwards;
			// Once for each of the step's iterations.
			d -= (d - n * dot(d, n)) * min(FRICTION * length(d) * s.cell / float(s.iterations), 1.0);
		}
	}
	if (dot(to.xz, way()) < s.lip - s.inlet) {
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
	if (i == 0u && s.iteration == 0u) {
		waiting = entered;
		entered = 0u; // a new step: none has come in yet
	}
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
	// Up to the lip the water runs as the river's does, whatever the falling water does.
	if (mass >= LEAST_MASS && dot(game.xz, way()) < s.lip)
		d = displacement(river_speed(dot(game.xz, across_way())));
	else
		d = keep_in(game, d);
	nodes[i] = vec4(d, volume);
}
)glsl";

// Each particle: from the second iteration on, its displacement and deformation from the grid
// (G2P); on the last it moves, falls and waits to come in again once it has run through. Then its
// liquid constraint, and it scatters into the next grid (P2G).
inline constexpr const char *FallWaterParticles = R"glsl(
const float SINKING = 0.1; // the chance a step that a particle under the pool's surface drains
const float RESERVE = 0.05; // of the particles, that should be waiting to come in
const float SPRAY = 0.1; // of the water at rest around it, below which a particle is spray
const float STILL_SPEED = 0.5; // metres a second: water this slow has come to rest
void grid_add(uint at, int value)
{
	if (s.flip == 0u)
		atomicAdd(grid_b[at], value);
	else
		atomicAdd(grid_a[at], value);
}

// Has a particle come in with the river's water, some seconds ago: since then it has run to the lip
// and fallen freely, down to the ground where it meets it. Each strip gets as many as its share of
// the water. Where they come in is spread evenly, not by chance, so that the flow is the same every
// moment: by the additive recurrence R2 (Martin Roberts, "The Unreasonable Effectiveness of
// Quasirandom Sequences", 2018), in whole numbers, which stay exact however long it runs.
void come_in(uint i, uint serial, float seconds)
{
	const float WHOLE = 4294967296.0;
	float share = min(float(serial * 3242174889u) / WHOLE, 0.999999); // rounded, it could be 1
	float down = float(serial * 2447445414u) / WHOLE;
	uint k = 0u;
	while (k + 1u < s.strips && lip[k].water.w <= share)
		k++;
	Strip strip = lip[k];
	float before = k > 0u ? lip[k - 1u].water.w : 0.0;
	float part = clamp((share - before) / max(strip.water.w - before, 1e-9), 0.0, 1.0);
	float across = strip.water.x + (part - 0.5) * strip.flow.z;
	float falling = max(seconds - s.inlet / max(strip.flow.x, 1e-3), 0.0);
	// Aside for as long as it's in the river, and on from there as it falls.
	float aside = in_banks(across + strip.flow.y * (seconds - falling)) + strip.flow.y * falling;
	vec2 at = way() * (s.lip - s.inlet + strip.flow.x * seconds) + across_way() * aside;
	float y = strip.water.y - strip.water.z * down - 0.5 * GRAVITY * falling * falling;
	// Never higher than the river's surface: a rock beside the channel isn't what it comes from.
	vec3 cells = to_cells(vec3(at.x, min(max(y, ground_at(at)), strip.water.y), at.y));
	positions[i] = vec4(to_game(clamp(cells, vec3(GUARD), vec3(grid_size()) - GUARD)), 1.0);
	vec3 d = displacement(strip.flow.xy);
	d.y = -GRAVITY * falling * s.dt / s.cell;
	motions[i] = vec4(d, 1.0);
	for (uint c = 0u; c < 3u; c++)
		deformations[i * 3u + c] = vec4(0.0);
}

void main()
{
	uint i = gl_GlobalInvocationID.x;
	if (i >= s.count)
		return;
	bool last = s.iteration + 1u == s.iterations;
	if (positions[i].w < 0.5) {
		if (!last)
			return;
		// As many come in as the river brings in a step, one after the other. On the first step they
		// are all those that are on their way down, the first of them the longest.
		uint ticket = atomicAdd(entered, 1u);
		if (ticket < s.quota) {
			float after = float(s.quota - ticket) - 0.5;
			come_in(i, s.serial + ticket, after * lip[0].flow.w);
		}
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
			// Ran out through the river or drained: it waits to come in again. Under the pool's
			// surface it drains a little at a time, so that a layer stays there for the fall to meet.
			// Water that has come to rest above it, in a hollow, drains the same way: otherwise the
			// hollow keeps it for good, and none is left to come in. Not the river's own.
			bool still = length(d) * s.cell / s.dt < STILL_SPEED && dot(game.xz, way()) > s.lip;
			// When few are left to come in, water that has landed on the rock goes too, the sooner the
			// fewer there are: the river's flow over the lip never stops for it.
			float landed = 0.0;
			if (dot(game.xz, way()) > s.lip && game.y < ground_at(game.xz) + 0.5 * s.cell)
				landed = 1.0 - min(float(waiting) / (RESERVE * float(s.count)), 1.0);
			float chance = SINKING * (game.y < s.pool || still ? 1.0 : landed);
			bool sunk = random01(random(i * 7919u + s.frame * 104729u)) < chance;
			if (sunk || game.y < s.drain_level || dot(game.xz, way()) > s.beyond) {
				positions[i].w = 0.0;
				return;
			}
			// Out of the ground, and not back past where it came in; nothing holds it at the sides.
			// Up to the lip it's the river's, which has its own bed.
			float along = max(dot(game.xz, way()), s.lip - s.inlet);
			float across = dot(game.xz, across_way());
			if (along < s.lip)
				across = in_banks(across);
			game.xz = way() * along + across_way() * across;
			if (along < s.lip) {
				d = displacement(river_speed(across));
			} else {
				game.y = max(game.y, ground_at(game.xz));
				d = keep_in(game, d);
			}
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

// The mist, whose pieces lie past the water's particles in the same buffers: in a motion, a piece's
// speed in metres a second and its age in seconds. Spray that has broken away sheds it. It's so
// fine that the air stops its fall almost at once: from there it goes where the air takes it, and
// is gone after some seconds. It carries none of the water, and no water feels it.
inline constexpr const char *FallWaterMist = R"glsl(
const float STARTS = 0.02; // the chance a step that a free piece looks for spray to come from
const vec2 LASTS = vec2(4.0, 8.0); // seconds
const float BRAKED = 0.25; // seconds in which the air takes most of its own speed
const vec3 WIND = vec3(0.7, 0.0, -0.35); // metres a second, as lava_burst.gdshader's in Godot's world
const float PUSHED = 0.6; // metres a second that the fall pushes the air away along its way
const float RISES = 0.25; // metres a second that the air rises at beside the fall
const float SWIRLS = 0.45; // metres a second that it eddies at
const float OVER_GROUND = 0.3; // metres that it keeps above the ground and the pool

void main()
{
	uint piece = gl_GlobalInvocationID.x;
	uint i = s.count + piece;
	if (i >= uint(positions.length()))
		return;
	float life = mix(LASTS.x, LASTS.y, random01(piece * 7919u + 17u));
	if (positions[i].w < 0.5) {
		uint seed = random(piece * 7919u + s.frame * 104729u);
		if (random01(seed + 1u) > STARTS)
			return;
		uint from = random(seed + 2u) % s.count;
		vec4 spray = positions[from];
		if (spray.w < 1.5 || dot(spray.xz, way()) < s.lip || spray.y < s.pool)
			return;
		positions[i] = vec4(spray.xyz, 3.0);
		motions[i] = vec4(motions[from].xyz * s.cell / s.dt, 0.0);
		return;
	}
	vec3 game = positions[i].xyz;
	vec3 speed = motions[i].xyz;
	float age = motions[i].w + s.dt;
	if (age >= life) {
		positions[i].w = 0.0;
		return;
	}
	// Eddies some metres across, which pieces near each other share.
	float seconds = float(s.frame) * s.dt;
	vec3 swirl = vec3(sin(game.y * 0.9 + seconds * 0.7) + sin(game.z * 0.5 - seconds * 0.4),
			sin(game.x * 0.6 + seconds * 0.5) + sin(game.z * 0.8 + seconds * 0.8),
			sin(game.x * 0.7 - seconds * 0.6) + sin(game.y * 0.6 + seconds * 0.3)) * 0.5;
	vec3 air = WIND + vec3(way().x, 0.0, way().y) * PUSHED + vec3(0.0, RISES, 0.0) + swirl * SWIRLS;
	speed += (air - speed) * (1.0 - exp(-s.dt / BRAKED));
	game += speed * s.dt;
	game.y = max(game.y, max(ground_at(game.xz), s.pool) + OVER_GROUND);
	positions[i] = vec4(game, 3.0 + age / life);
	motions[i] = vec4(speed, age);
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
// particles' water is in it: the river above the lip has its own surface.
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

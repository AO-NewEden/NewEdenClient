// SPDX-License-Identifier: GPL-3.0-only
#pragma once

// The compute kernels of RiverWater: ShallowWater's scheme (src/data/shallow_water.cpp, which says
// where it comes from) for the GPU, value for value. A change to one belongs in the other too.
//
// Each step, RiverWaterFastest finds the fastest wave, RiverWaterPlan sets how long the step can
// be, RiverWaterSides finds each cell's water at its four sides and its foam, and RiverWaterChange
// moves the water on. A step that has no time left to run copies the water as it is; if none is left
// after the first pair of steps, the others don't run at all, which leaves the water where it is, as
// they are even in number. After the last one, RiverWaterPicture hands the water to the liquids'
// shader.

namespace neweden {

inline constexpr char RiverWaterCommon[] = R"glsl(#version 450

const float STEEPNESS = 1.0; // theta of the slope limiter
const float MOST_FOAM = 10.0;
const float UNBROKEN = 0.12; // foam a second that water would make but for not breaking up yet
const float SMOOTH = 0.02; // of its depth a second that water can run up its bed and not break
const float MOST_RISE = 1.0; // of its depth a second that counts, or films would be all foam
const float SHALLOWEST = 0.1; // metres that water counts as deep at least, for that
const float UNMOVED = 2.5; // metres of depth from which what the bed does isn't seen on top
const float MOST_SPREAD = 0.2; // of the foam's difference to a neighbour, a step
const float STEP_SHARE = 0.25; // of what a wave crosses a cell in, that a step may take
const float DRY = 0.001; // metres below which a cell counts as dry
const float FREE = -1e30; // as RiverWater has it: the level of a cell that isn't held or refilled
const float OUTLET = -2e30; // and of one that the water beside it leaves into

layout(push_constant, std430) uniform Settings {
	uint columns;
	uint rows;
	float cell; // metres
	float added; // seconds to run on by, on top of those left
	float most; // seconds that may be left to run
	float gravity;
	float roughness;
	float fastest; // metres a second
	float foam_spreads;
	float foam_from_pressing;
	float foam_from_steepness;
	float foam_fades;
	uvec2 place; // of its first corner in the picture of all rivers
	float refill;
	float leaves; // metres a second that water leaves at, into an outlet
	float foam_from_rising;
	float backs_up; // metres that a river may stand above the level it's refilled to
	float drains;
	float foam_from_striking;
	uint decides; // 1 on the step that says whether those after it run
	float runs_at; // metres a second that a river runs along its course at the least
	float hurries;
	float unused; // the settings go to the device in steps of 16 bytes
} s;

// A cell's water at its four sides: left, right, down and up.
struct Sides {
	vec4 speed_x;
	vec4 speed_y;
	vec4 depth;
	vec4 level;
	vec4 bed;
};

layout(set = 0, binding = 0, std430) readonly buffer Ground { float ground[]; };
layout(set = 0, binding = 1, std430) readonly buffer Held { float held[]; };
// Depth, the speed along the columns and along the rows, and foam.
layout(set = 0, binding = 2, std430) readonly buffer Now { vec4 now[]; };
layout(set = 0, binding = 3, std430) buffer Next { vec4 next[]; };
layout(set = 0, binding = 4, std430) buffer SidesOf { Sides sides_of[]; };
layout(set = 0, binding = 5, std430) buffer Time {
	uint fastest_wave; // a float's bits, which order as the floats do from 0 up
	float left; // seconds still to run
	float taken; // by this step
	float ran; // seconds, in all
};
// The level that a cell is refilled to; 1 if that only adds, plus half the share of the cell that
// something thin fills; the metres that fall in a second; and the foam that those make in one.
layout(set = 0, binding = 6, std430) readonly buffer Refilled { vec4 refilled[]; };
// The way that a river takes there, along the columns and the rows, 0 where it's no river's; and how
// fast it runs, or leaves if that's an outlet, 0 for as fast as the settings have it.
layout(set = 0, binding = 7, std430) readonly buffer Ways { vec4 ways[]; };

uint index_of(uint column, uint row)
{
	return row * s.columns + column;
}

// The least of three slopes if all rise, the least steep if all fall, and none if they disagree.
vec4 minmod(vec4 a, vec4 b, vec4 c)
{
	vec4 sum = sign(a) + sign(b) + sign(c);
	return mix(mix(vec4(0.0), max(a, max(b, c)), equal(sum, vec4(-3.0))), min(a, min(b, c)),
			equal(sum, vec4(3.0)));
}
)glsl";

// Each cell: how fast a wave runs over it.
inline constexpr char RiverWaterFastest[] = R"glsl(
layout(local_size_x = 64) in;

void main()
{
	uint i = gl_GlobalInvocationID.x;
	if (i >= s.columns * s.rows)
		return;
	vec4 water = now[i];
	if (water.x < DRY)
		return;
	float wave = max(abs(water.y), abs(water.z)) + sqrt(s.gravity * water.x);
	atomicMax(fastest_wave, floatBitsToUint(wave));
}
)glsl";

// Once: how much of the time that's left this step takes.
inline constexpr char RiverWaterPlan[] = R"glsl(
layout(local_size_x = 1) in;

// How many groups of 64 cells the steps after the first ones run for.
layout(set = 0, binding = 8, std430) writeonly buffer Groups { uint groups[3]; };

void main()
{
	left = min(left + s.added, s.most);
	float wave = uintBitsToFloat(fastest_wave);
	taken = wave > 0.0 ? min(left, STEP_SHARE * s.cell / wave) : left;
	left -= taken;
	ran += taken;
	fastest_wave = 0u;
	if (s.decides == 1u) {
		groups[0] = left > 0.0 ? (s.columns * s.rows + 63u) / 64u : 0u;
		groups[1] = 1u;
		groups[2] = 1u;
	}
}
)glsl";

// Each cell: its water at its four sides, from how it changes towards its neighbours; and its
// foam, carried along with the water.
inline constexpr char RiverWaterSides[] = R"glsl(
layout(local_size_x = 64) in;

vec4 water_at(uint column, uint row)
{
	uint i = index_of(column, row);
	return vec4(now[i].xyz, now[i].x + ground[i]);
}

// Towards an outlet the water goes on as it is, not down to the empty cell there.
vec4 water_beside(uint column, uint row, vec4 here)
{
	return held[index_of(column, row)] == OUTLET ? here : water_at(column, row);
}

vec4 slopes(vec4 lower, vec4 here, vec4 higher)
{
	return minmod(STEEPNESS * (here - lower), 0.5 * (higher - lower), STEEPNESS * (higher - here))
			/ s.cell;
}

// The bed's slope between two of a cell's sides, with its height in the middle.
float bed_slope(float lower, float middle, float higher)
{
	return minmod(vec4(STEEPNESS * (middle - lower)), vec4(0.5 * (higher - lower)),
			vec4(STEEPNESS * (higher - middle))).x / s.cell;
}

float foam_at(uint column, uint row)
{
	return now[index_of(column, row)].w;
}

void main()
{
	uint i = gl_GlobalInvocationID.x;
	if (i >= s.columns * s.rows)
		return;
	if (taken <= 0.0) {
		next[i].w = now[i].w;
		return;
	}
	uint column = i % s.columns;
	uint row = i / s.columns;
	uint higher_column = min(column + 1u, s.columns - 1u);
	uint lower_column = column > 0u ? column - 1u : 0u;
	uint higher_row = min(row + 1u, s.rows - 1u);
	uint lower_row = row > 0u ? row - 1u : 0u;
	// Depth, the two speeds, and level.
	vec4 here = water_at(column, row);
	vec4 left_water = water_beside(lower_column, row, here);
	vec4 right_water = water_beside(higher_column, row, here);
	vec4 down_water = water_beside(column, lower_row, here);
	vec4 up_water = water_beside(column, higher_row, here);

	vec4 along_columns = slopes(left_water, here, right_water);
	vec4 along_rows = slopes(down_water, here, up_water);
	vec4 half_column = 0.5 * s.cell * along_columns; // what it changes by over half a cell
	vec4 half_row = 0.5 * s.cell * along_rows;

	Sides sides;
	sides.speed_x = vec4(0.0);
	sides.speed_y = vec4(0.0);
	sides.depth = here.x + vec4(-half_column.x, half_column.x, -half_row.x, half_row.x);
	sides.level = here.w + vec4(-half_column.w, half_column.w, -half_row.w, half_row.w);
	if (here.x >= DRY) {
		vec4 share = sides.depth.yxwz / here.x * vec4(-1.0, 1.0, -1.0, 1.0);
		sides.speed_x = here.y + share * vec4(half_column.yy, half_row.yy);
		sides.speed_y = here.z + share * vec4(half_column.zz, half_row.zz);
	}
	sides.bed = sides.level - sides.depth;
	float bed = 0.25 * (sides.bed.x + sides.bed.y + sides.bed.z + sides.bed.w);

	// A cell that is only partly under water: its surface can't be steeper than its bed is.
	if (sides.bed.x > left_water.w || sides.bed.y > right_water.w) {
		float slope = bed_slope(sides.bed.x, bed, sides.bed.y);
		if (abs(along_columns.w) > abs(slope)) {
			along_columns.w = along_columns.x + slope;
			half_column.w = 0.5 * s.cell * along_columns.w;
			sides.level.xy = here.w + vec2(-half_column.w, half_column.w);
		}
	}
	if (sides.bed.z > down_water.w || sides.bed.w > up_water.w) {
		float slope = bed_slope(sides.bed.z, bed, sides.bed.w);
		if (abs(along_rows.w) > abs(slope)) {
			along_rows.w = along_rows.x + slope;
			half_row.w = 0.5 * s.cell * along_rows.w;
			sides.level.zw = here.w + vec2(-half_row.w, half_row.w);
		}
	}
	sides_of[i] = sides;

	// Its foam is what the water brings from where it came from, and what is made here: where the
	// water is pressed together or pulled apart, where its surface is steep, where it runs up a rock
	// or a hill that comes near its surface, where it strikes something thin that stands in it, and
	// where water falls into it; but none where it runs all but evenly. It spreads to its neighbours, and fades. A dry cell has none.
	if (here.x < DRY) {
		next[i].w = 0.0;
		return;
	}
	vec2 from = clamp(vec2(column, row) - here.yz / s.cell * taken, vec2(0.0),
			vec2(s.columns - 1u, s.rows - 1u));
	uvec2 first = uvec2(from);
	uvec2 second = min(first + 1u, uvec2(s.columns - 1u, s.rows - 1u));
	vec2 part = from - vec2(first);
	float brought = mix(mix(foam_at(first.x, first.y), foam_at(second.x, first.y), part.x),
			mix(foam_at(first.x, second.y), foam_at(second.x, second.y), part.x), part.y);
	float breaking = s.foam_from_pressing * length(vec2(along_columns.y, along_rows.z))
			+ s.foam_from_steepness * length(vec2(along_columns.w, along_rows.w)) - UNBROKEN;
	// How fast the bed rises under the current, up to the water's surface.
	vec4 beds = min(vec4(ground[index_of(lower_column, row)], ground[index_of(higher_column, row)],
			ground[index_of(column, lower_row)], ground[index_of(column, higher_row)]), here.w);
	float rises = 0.5 / s.cell * dot(here.yz, vec2(beds.y - beds.x, beds.w - beds.z));
	float runs_up = min(rises / max(here.x, SHALLOWEST), MOST_RISE) - SMOOTH;
	bool is_lake = refilled[i].x != FREE && refilled[i].y < 1.0; // it only drifts
	float shoals = is_lake ? 0.0 : max(runs_up, 0.0) * max(1.0 - here.x / UNMOVED, 0.0);
	float strikes = fract(refilled[i].y) * 2.0 * dot(here.yz, here.yz);
	float made = brought + taken * (max(breaking, 0.0) + s.foam_from_rising * shoals
			+ s.foam_from_striking * strikes + refilled[i].w);
	made += min(s.foam_spreads * taken / (s.cell * s.cell), MOST_SPREAD)
			* (foam_at(lower_column, row) + foam_at(higher_column, row)
				+ foam_at(column, lower_row) + foam_at(column, higher_row)
				- 4.0 * foam_at(column, row));
	made -= s.foam_fades * made * taken;
	next[i].w = clamp(made, 0.0, MOST_FOAM);
}
)glsl";

// Each cell: its water at the step's end, from what flows across its four sides, the slope of its
// bed and what the bed holds back.
inline constexpr char RiverWaterChange[] = R"glsl(
layout(local_size_x = 64) in;

// What flows across a side between the water on its lower side and that on its higher one, each
// its depth, its speed across the side and its speed along it: the HLL flux.
vec3 flow_across(vec3 lower, vec3 higher)
{
	// No less than no water: over a bed that rises above a cell's surface the depth would be
	// negative, and its wave's speed no number.
	lower.x = max(lower.x, 0.0);
	higher.x = max(higher.x, 0.0);
	float lower_root = sqrt(s.gravity * lower.x);
	float higher_root = sqrt(s.gravity * higher.x);
	float slowest = min(min(lower.y - lower_root, higher.y - higher_root), 0.0);
	float quickest = max(max(lower.y + lower_root, higher.y + higher_root), 0.0);
	if (slowest == quickest)
		return vec3(0.0);
	vec3 lower_flow = vec3(lower.x * lower.y,
			lower.x * lower.y * lower.y + 0.5 * s.gravity * lower.x * lower.x,
			lower.x * lower.y * lower.z);
	vec3 higher_flow = vec3(higher.x * higher.y,
			higher.x * higher.y * higher.y + 0.5 * s.gravity * higher.x * higher.x,
			higher.x * higher.y * higher.z);
	vec3 lower_amount = vec3(lower.x, lower.y * lower.x, lower.z * lower.x);
	vec3 higher_amount = vec3(higher.x, higher.y * higher.x, higher.z * higher.x);
	return (quickest * lower_flow - slowest * higher_flow
			+ quickest * slowest * (higher_amount - lower_amount)) / (quickest - slowest);
}

// Beyond the grid's edge, which is a wall: the cell's own water in a mirror, coming back as fast
// as it goes out, so that nothing flows across. An outlet is the same, but for the speed halfway
// between the two, which is what the water leaves at (see leaving()).
Sides across_columns(Sides sides)
{
	sides.speed_x = -sides.speed_x.yxzw;
	sides.speed_y = sides.speed_y.yxzw;
	sides.depth = sides.depth.yxzw;
	sides.level = sides.level.yxzw;
	sides.bed = sides.bed.yxzw;
	return sides;
}

Sides across_rows(Sides sides)
{
	sides.speed_x = sides.speed_x.xywz;
	sides.speed_y = -sides.speed_y.xywz;
	sides.depth = sides.depth.xywz;
	sides.level = sides.level.xywz;
	sides.bed = sides.bed.xywz;
	return sides;
}

// Twice the speed that water of a depth leaves at, into an outlet: no faster than a wave runs in it,
// or shallow water would be torn away.
float leaving(uint outlet, float depth)
{
	float speed = ways[outlet].z > 0.0 ? ways[outlet].z : s.leaves;
	return 2.0 * min(speed, sqrt(s.gravity * max(depth, 0.0)));
}

// What a cell beside a held one adds to its speed, and in z that it does.
vec3 speed_beside(uint beside, float depth)
{
	vec4 water = now[beside];
	if (held[beside] != FREE || water.x < DRY)
		return vec3(0.0);
	return vec3(water.yz * (water.x / max(water.x, depth)), 1.0);
}

// The speed of a held cell's water: what flows in the free cells beside it goes on through it. If
// it stood still, the water there would have to be dragged off, and its level would drop in a step.
vec2 held_speed(uint i, uint column, uint row, float depth)
{
	if (depth < DRY)
		return vec2(0.0);
	vec3 sum = vec3(0.0);
	if (column > 0u)
		sum += speed_beside(i - 1u, depth);
	if (column + 1u < s.columns)
		sum += speed_beside(i + 1u, depth);
	if (row > 0u)
		sum += speed_beside(i - s.columns, depth);
	if (row + 1u < s.rows)
		sum += speed_beside(i + s.columns, depth);
	return sum.z > 0.0 ? sum.xy / sum.z : vec2(0.0);
}

void main()
{
	uint i = gl_GlobalInvocationID.x;
	if (i >= s.columns * s.rows)
		return;
	if (taken <= 0.0) {
		next[i].xyz = now[i].xyz;
		return;
	}
	uint column = i % s.columns;
	uint row = i / s.columns;
	if (held[i] != FREE) {
		float depth = max(held[i] - ground[i], 0.0);
		next[i] = vec4(depth, held_speed(i, column, row, depth), 0.0);
		return;
	}
	Sides here = sides_of[i];
	Sides left_sides = across_columns(here);
	Sides right_sides = left_sides;
	Sides down_sides = across_rows(here);
	Sides up_sides = down_sides;
	if (column > 0u) {
		if (held[i - 1u] == OUTLET)
			left_sides.speed_x -= leaving(i - 1u, here.depth.x);
		else
			left_sides = sides_of[i - 1u];
	}
	if (column + 1u < s.columns) {
		if (held[i + 1u] == OUTLET)
			right_sides.speed_x += leaving(i + 1u, here.depth.y);
		else
			right_sides = sides_of[i + 1u];
	}
	if (row > 0u) {
		if (held[i - s.columns] == OUTLET)
			down_sides.speed_y -= leaving(i - s.columns, here.depth.z);
		else
			down_sides = sides_of[i - s.columns];
	}
	if (row + 1u < s.rows) {
		if (held[i + s.columns] == OUTLET)
			up_sides.speed_y += leaving(i + s.columns, here.depth.w);
		else
			up_sides = sides_of[i + s.columns];
	}

	// The neighbours' water at the sides they share with this cell: left, right, down and up. The
	// bed there, between the two, and the depths over it.
	vec4 other_bed = vec4(left_sides.bed.y, right_sides.bed.x, down_sides.bed.w, up_sides.bed.z);
	vec4 other_level =
			vec4(left_sides.level.y, right_sides.level.x, down_sides.level.w, up_sides.level.z);
	vec4 other_depth =
			vec4(left_sides.depth.y, right_sides.depth.x, down_sides.depth.w, up_sides.depth.z);
	vec4 beds = min(max(here.bed, other_bed), min(here.level, other_level));
	vec4 inner = min(here.level - beds, here.depth);
	vec4 outer = min(other_level - beds, other_depth);

	vec3 across_left = flow_across(vec3(outer.x, left_sides.speed_x.y, left_sides.speed_y.y),
			vec3(inner.x, here.speed_x.x, here.speed_y.x));
	vec3 across_right = flow_across(vec3(inner.y, here.speed_x.y, here.speed_y.y),
			vec3(outer.y, right_sides.speed_x.x, right_sides.speed_y.x));
	// Along the rows the two speeds change places.
	vec3 across_down = flow_across(vec3(outer.z, down_sides.speed_y.w, down_sides.speed_x.w),
			vec3(inner.z, here.speed_y.z, here.speed_x.z)).xzy;
	vec3 across_up = flow_across(vec3(inner.w, here.speed_y.w, here.speed_x.w),
			vec3(outer.w, up_sides.speed_y.z, up_sides.speed_x.z)).xzy;

	float middle_depth = 0.25 * (inner.x + inner.y + inner.z + inner.w);
	float bed = 0.25 * (beds.x + beds.y + beds.z + beds.w);
	float push = -s.gravity / s.cell * 0.5;
	vec3 from_bed = vec3(0.0,
			push * ((middle_depth + inner.x) * (bed - beds.x)
					+ (middle_depth + inner.y) * (beds.y - bed)),
			push * ((middle_depth + inner.z) * (bed - beds.z)
					+ (middle_depth + inner.w) * (beds.w - bed)));
	vec3 rate = from_bed - (across_right - across_left) / s.cell - (across_up - across_down) / s.cell;

	vec4 water = now[i];
	float depth = max(water.x + taken * rate.x, 0.0);
	// What refills it runs along with the water that is there.
	float full_depth = depth;
	if (refilled[i].x != FREE) {
		float full = max(refilled[i].x - ground[i], 0.0);
		bool only_adds = refilled[i].y >= 1.0;
		bool is_over = only_adds && depth > full + s.backs_up;
		float share = taken * (is_over ? s.drains : s.refill);
		if (full > depth || !only_adds || is_over)
			full_depth = (depth + share * (is_over ? full + s.backs_up : full)) / (1.0 + share);
	}
	full_depth += taken * refilled[i].z;
	if (depth <= 0.0) {
		next[i] = vec4(full_depth, 0.0, 0.0, 0.0);
		return;
	}
	// The bed holds the water back, the more the shallower and faster it is; taken into account at
	// the step's end, so that it can't turn the water around.
	float slowed = water.x < DRY ? 0.0
			: s.gravity * s.roughness * s.roughness * pow(water.x, -4.0 / 3.0) * length(water.yz);
	vec2 speed = (water.x * water.yz + taken * rate.yz) / (1.0 + taken * slowed) / depth;
	// On along the river's course, where nothing else has it run: the deeper, the more.
	vec2 way = ways[i].xy;
	float runs_at = ways[i].z > 0.0 ? ways[i].z : s.runs_at;
	float lacks = max(runs_at * length(way) - dot(speed, way), 0.0);
	float gains = taken * s.hurries * min(depth, 1.0);
	speed += way * lacks * gains / (1.0 + gains);
	// Only slowed, with all of its water kept.
	float fast = length(speed);
	if (fast > s.fastest)
		speed *= s.fastest / fast;
	next[i].xyz = vec3(full_depth, speed);
}
)glsl";

// Each corner of the cells, for drawing: the level of the water around it, the speed it runs at
// across Godot's x and z, and its foam, which is -1 where there is no water near.
inline constexpr char RiverWaterPicture[] = R"glsl(
layout(local_size_x = 64) in;

layout(set = 0, binding = 8, rgba32f) uniform writeonly image2D picture;

const float STANDING = 0.01; // metres of water that count
const float FILM = 0.25; // metres that are only a film where there should be more, or none
const float FAR_ABOVE = 2.0; // metres between two waters that are not the same, as in water_mesh.cpp

// Whether a cell has water that shows, as the mesh has it (isWet() in water_mesh.cpp). What a wave has
// left on a bank doesn't, or it would draw the surface up there, out of the ground.
bool shows(uint cell, float depth)
{
	float full = held[cell] == FREE ? refilled[cell].x - ground[cell] : 0.0;
	float least = held[cell] != FREE ? 0.0 : full > 0.0 ? min(full * 0.5, FILM) : FILM;
	return depth >= max(least, STANDING);
}

void main()
{
	uint i = gl_GlobalInvocationID.x;
	uint across = s.columns + 1u;
	if (i >= across * (s.rows + 1u))
		return;
	ivec2 corner = ivec2(i % across, i / across);
	ivec2 texel = ivec2(s.place) + corner;
	// Of the four cells at it, or else of those as far into the banks as the surface goes. Of these
	// only the water that is nearest, as the mesh has it: not that above or below a fall beside it.
	for (int around = 1; around <= 3; around += 2) {
		vec4 sum = vec4(0.0);
		float count = 0.0;
		ivec2 first = max(corner - around, ivec2(0));
		ivec2 last = min(corner + around, ivec2(s.columns, s.rows)) - 1;
		float nearest = 1e30;
		float of_nearest = 0.0;
		for (int row = first.y; row <= last.y && around > 1; row++) {
			for (int column = first.x; column <= last.x; column++) {
				uint cell = index_of(uint(column), uint(row));
				vec2 to = vec2(column, row) + 0.5 - vec2(corner);
				if (dot(to, to) < nearest && shows(cell, now[cell].x)) {
					nearest = dot(to, to);
					of_nearest = ground[cell] + now[cell].x;
				}
			}
		}
		for (int row = first.y; row <= last.y; row++) {
			for (int column = first.x; column <= last.x; column++) {
				uint cell = index_of(uint(column), uint(row));
				vec4 water = now[cell];
				if (!shows(cell, water.x)
						|| (around > 1 && abs(ground[cell] + water.x - of_nearest) > FAR_ABOVE))
					continue;
				sum += vec4(ground[cell] + water.x, water.y, -water.z, water.w);
				count += 1.0;
			}
		}
		if (count > 0.0) {
			imageStore(picture, texel, sum / count);
			return;
		}
	}
	imageStore(picture, texel, vec4(0.0, 0.0, 0.0, -1.0));
}
)glsl";

} // namespace neweden

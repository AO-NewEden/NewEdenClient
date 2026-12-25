// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "object_layout.h"
#include "playfield_ground.h"
#include "river_path.h"
#include "shallow_water.h"
#include "water_bodies.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace neweden {

// The grid that a body's moving water is simulated on (see ShallowWater): a box around its
// waterways, with the ground in each cell, the water it starts with, and the cells whose level is
// kept.
//
// The water is there from the start, up to the game's planes, so that nothing has to fill up.
// All of the body's own water in the box runs free, the river's and that of the lake it leaves
// alike, and is refilled towards the planes' level: that is only how full it is. So a lake drifts
// towards its outlet, and a river whose planes slope runs down them. The box reaches some way into
// a lake at the head of a river, so that its water is at rest by the box's edge.
//
// The water of any other body in the box is kept at its level, or left out if it stands higher:
// what falls from it is FallWater's. Where a reach ends at a spill, the
// cells are kept at the level of the water it runs into, or are outlets at a drop, which is where
// the water leaves the grid.
struct RiverGrid
{
    std::size_t body = 0; // whose water it is, of those given
    // The corner where column 0 and row 0 begin, in the game's coordinates. The middle of the cell
    // in column c and row r is at x + (c + 0.5) * cellSize, z + (r + 0.5) * cellSize.
    float x = 0;
    float z = 0;
    float cellSize = 0;
    std::uint32_t columns = 0;
    std::uint32_t rows = 0;
    // These have a value for each cell, row by row.
    std::vector<float> ground; // its height at the cell's middle, or of a rock that stands there
    std::vector<float> levels; // of the water at the start; NaN where the cell starts dry
    std::vector<float> held; // the level the cell is kept at; NaN where its water runs free
    std::vector<float> refilled; // the level its free water is refilled to; NaN where it isn't
    // Whether refilling only adds water there: in the channel of a river that has somewhere to leave,
    // so that what it brings all runs on. A lake is also kept from standing too high.
    std::vector<char> runs;
    std::vector<float> poured; // metres of water a second that a fall brings (see pourFall())
    // The middles of the cells where the grid's edge cuts through the body's own water, x and z.
    std::vector<std::array<float, 2>> cuts;

    std::size_t index(std::uint32_t column, std::uint32_t row) const
    {
        return std::size_t(row) * columns + column;
    }
};

// A grid for each body that has waterways in the network, with cells of cellSize metres.
//
// Statics are the playfield's placed objects. Where any of them stands on the ground, such as a
// rock, its top is the cell's ground. Water runs under one with a gap below it, such as a bridge,
// and through sheets with holes in them, such as leaves.
std::vector<RiverGrid> findRiverGrids(const RiverNetwork &network,
                                      std::span<const WaterBody> bodies,
                                      const PlayfieldGround &ground, float cellSize = 1,
                                      std::span<const PlacedModel> statics = {});

// The same with a size of its own for each body's cells, which are as many as the bodies.
std::vector<RiverGrid> findRiverGrids(const RiverNetwork &network,
                                      std::span<const WaterBody> bodies,
                                      const PlayfieldGround &ground,
                                      std::span<const float> cellSizes,
                                      std::span<const PlacedModel> statics);

// The grid's water as it starts.
ShallowWater startWater(const RiverGrid &grid);

// How much of the simulated water's level and speed shows at a place, from 1 down to 0 where the
// grid's edge cuts through the body's water: beyond, that lies still at its planes' level.
float shownAt(const RiverGrid &grid, float x, float z);

// Replaces the grid's levels by those of its water once it runs: its cells, row by row.
void setLevels(RiverGrid &grid, std::span<const ShallowWater::Cell> water);

// Where each grid's water lies in one picture of them all, which has a texel at every corner of
// their cells.
struct RiverAtlas
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::array<std::uint32_t, 2>> places; // each grid's first column and row in it
};

// At least a texel is free between any two grids, and past the last ones.
RiverAtlas placeRivers(std::span<const RiverGrid> grids);

} // namespace neweden

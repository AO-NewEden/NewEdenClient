// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "liquid_shape.h"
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
// the water leaves the grid. Where it runs out over the playfield's edge they are kept at its own.
struct RiverGrid
{
    std::size_t body = 0; // whose water it is, of those given
    bool isClosed = false; // it has no waterway: a lake that only falls stir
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
    // so that what it brings all runs on, and in all of the body's water once a fall pours into it.
    // Any other lake is also kept from standing too high.
    std::vector<char> runs;
    // The way that a river takes through the cell, along its columns and its rows: of length 1 in the
    // channel, down to 0 beside it. Its water runs on that way, however level the planes are. The lake
    // at a river's head drifts in the same way, only slower, to the nearest place where it leaves.
    std::vector<std::array<float, 2>> ways;
    // Metres a second that it runs at on that way, or leaves at in a cell that is an outlet: as its
    // reach states it (RiverPath::speed). 0 for what ShallowWater::Settings have.
    std::vector<float> speeds;
    std::vector<float> poured; // metres of water a second that a fall brings (see pourFall())
    std::vector<float> striking; // and all that strike the water, where not all of it stays: it foams
    // The share of the cell, from 0 up to less than 1, in which something stands out of the water that
    // the cell's ground may not have: a bridge's pillar that is too thin for it, or that ends below the
    // surface without reaching the bed. The water foams at it, but isn't held up.
    std::vector<float> obstructed;
    // How near each part of the cells is to something that stands in the water without joining the
    // shore, such as a pillar or a rock: 255 at it, down to 0 at StandingReach from it. Each cell has
    // Parts by Parts of them, and they too go row by row over the grid. Empty if nothing does.
    static constexpr std::uint32_t Parts = 4;
    static constexpr float StandingReach = 1.5f; // metres
    std::vector<std::uint8_t> standing;
    // The middles of the cells where the grid's edge cuts through the body's own water, x and z.
    std::vector<std::array<float, 2>> cuts;

    std::size_t index(std::uint32_t column, std::uint32_t row) const
    {
        return std::size_t(row) * columns + column;
    }
};

// A grid for each body that has waterways in the network, or that one of the falls lands in, with
// cells of cellSize metres. A lake that has none is only run around the falls' feet, where they
// churn it up. It has no way out, so what falls in is taken away again by its refilling, and the
// ground in the cells past its shore stands above its water.
//
// Statics are the playfield's placed objects. Where any of them stands on the ground, such as a
// rock, its top is the cell's ground. Water runs under one with a gap below it, such as a bridge,
// and through sheets with holes in them, such as leaves.
std::vector<RiverGrid> findRiverGrids(const RiverNetwork &network,
                                      std::span<const WaterBody> bodies,
                                      const PlayfieldGround &ground, float cellSize = 1,
                                      std::span<const PlacedModel> statics = {},
                                      std::span<const FallGuide> falls = {});

// The same with a size of its own for each body's cells, which are as many as the bodies.
std::vector<RiverGrid> findRiverGrids(const RiverNetwork &network,
                                      std::span<const WaterBody> bodies,
                                      const PlayfieldGround &ground,
                                      std::span<const float> cellSizes,
                                      std::span<const PlacedModel> statics,
                                      std::span<const FallGuide> falls);

// The grid's water as it starts.
ShallowWater startWater(const RiverGrid &grid);

// Has the body's own water run from some of its cells, where cubic metres a second come in, to the
// outlets, by the shortest way through it. Each part of that runs as fast as it takes for all of it
// to get through there: slowly in a lake, and fast where that's narrow. The channel of a river keeps
// its own ways, and a lake that drifts faster by itself keeps that. Does nothing if no water leads
// from those cells to an outlet.
void leadToOutlets(RiverGrid &grid, std::span<const std::size_t> cells, double discharge);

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

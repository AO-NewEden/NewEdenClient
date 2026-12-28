// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "playfield_ground.h"
#include "playfield_water.h"
#include "river_grid.h"
#include "sea_map.h"
#include "water_bodies.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace neweden {

// Where a fall's own surface takes over from the river's: a line across the river, before the lip.
// Along is a place's distance along the fall's way (way's x and z with the place's), across its
// distance across it ((-z, x) with the place's).
struct WaterCut
{
    std::array<float, 2> way{};
    float along = 0; // the line: the river's surface ends there
    float end = 0; // along: how far beyond it no water of the river is drawn
    float level = 0; // the height of the water at the lip
    float above = 0; // the height that tells the river's water from the pool that it falls into
    std::vector<float> columns; // across, ascending: where the fall's surface has its vertices
    // Along, ascending, from the line to the lip: its vertices on its two sides there. Beside them
    // the river's surface goes on to the lip, as wide as its water is; without any, to the line.
    std::vector<float> rows;
    // Which river it ends; -1 if that isn't simulated. Of the water that this river has beside its own
    // course below the lip nothing is drawn: it's what ran around the fall, down the banks.
    std::int32_t grid = -1;
};

// The surface of all still and running water of a playfield, as one mesh: corners that touch are
// the same vertex. It has a square for each cell of the rivers' grids, and one for each cell of the
// ground elsewhere. The game's planes are no part of it; the bodies only have their levels.
struct WaterMesh
{
    struct Vertex
    {
        float x = 0;
        float z = 0;
        // Of the water there when the mesh was made; the planes' where a river's water is not all
        // shown.
        float level = 0;
        std::uint32_t type = 0; // of its liquid
        std::int32_t grid = -1; // which river's water has its level now; -1 for a lake's own
        float shown = 1; // how much of that river's level and speed counts here (shownAt())
    };

    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices; // three a triangle, clockwise seen from above with z north
};

// The grids have the levels of their water once it runs (setLevels()). The surface reaches a little
// way into the banks, so that the ground cuts it off at the shore. What is all sea is left out. The
// cuts' columns and rows get the places where the river's own vertices lie on the line and beside
// it, so that a fall's surface with vertices at all of them shares them.
WaterMesh buildWaterMesh(std::span<const WaterBody> bodies, const PlayfieldGround &ground,
                         std::span<const RiverGrid> grids, const SeaMap &sea,
                         std::span<WaterCut> cuts);

// The mesh's triangles, for what looks for water near a place.
std::vector<WaterTriangle> trianglesOf(const WaterMesh &mesh);

} // namespace neweden

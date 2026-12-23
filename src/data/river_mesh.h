// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "river_path.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace neweden {

// A waterway's surface: a strip of squares along its path, from bank to bank. Made as Waterways
// makes a river's mesh (generate_river_mesh() in its water_helper_methods.gd; Kasper Arnklit
// Frandsen, MIT), from a RiverPath in place of a curve drawn by hand.
//
// The strip is cut into steps along its length, each about as long as the river is wide. Each
// step has its own square of the river's maps (its flow, its foam, how far the banks are), all
// of them laid out side by side in one picture: mapPlace says where a vertex is in that.
struct RiverMesh
{
    struct Vertex
    {
        std::array<float, 3> place{}; // x, height, z
        // Across the river from 0 at its left bank to 1 at its right one, and along it counted
        // in steps from its upstream end.
        std::array<float, 2> across{};
        std::array<float, 2> mapPlace{}; // in the river's maps, each from 0 to 1
        std::array<float, 2> way{}; // the way the river runs there: x and z, of length 1
    };

    std::vector<Vertex> vertices;
    // Three for each triangle, anticlockwise seen from above in the game's coordinates: their
    // front is up.
    std::vector<std::uint32_t> corners;
    std::size_t steps = 0;
    std::size_t rowsInStep = 0; // squares along a step
    std::size_t squaresAcross = 0;
    std::size_t mapSide = 0; // steps along each side of the maps: mapSide * mapSide squares in all

    // The vertices of the row at the end of a step (rowsInStep) or at its start (0), from the left
    // bank to the right one. The first step's start is the strip's upstream edge.
    std::size_t vertexOf(std::size_t step, std::size_t row, std::size_t column) const
    {
        return (step * (rowsInStep + 1) + row) * (squaresAcross + 1) + column;
    }
};

// SquaresAcross is how many squares lie between the banks. IntoBank is how many metres the strip
// goes on into each bank, so that its edge is in the ground and not in the open.
RiverMesh buildRiverMesh(const RiverPath &path, std::size_t squaresAcross = 4,
                         float intoBank = 1);

} // namespace neweden

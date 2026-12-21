// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "playfield_water.h"

#include <array>
#include <span>
#include <vector>

namespace neweden {

// A corner of the surface that lava is drawn with, in the ground's coordinates.
struct LavaCorner
{
    std::array<float, 3> place{};
    std::array<float, 3> normal{0, 1, 0};
    std::array<float, 2> way{}; // the direction the nearest fall runs in; zero far from any
    // How much it looks like falling lava. It begins some metres before the lip, reaches 1 on the
    // fall, and ends some metres beyond its foot.
    float fall = 0;
    float splash = 0; // 1 where a fall lands in a pool and churns it up, sinking to 0 around it
};

// All of a playfield's lava as one surface, three corners for each triangle.
//
// The game has falls and pools as separate flat pieces, which meet in straight creases. Here a pool
// bends over into a fall, and a fall runs out into a pool.
std::vector<LavaCorner> buildLavaSurface(std::span<const WaterTriangle> water);

// The lines where falls run into a pool, from one end to the other.
std::vector<std::array<std::array<float, 3>, 2>> findLavaFallFeet(
        std::span<const WaterTriangle> water);

} // namespace neweden

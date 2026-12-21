// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "playfield_ground.h"
#include "playfield_water.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace neweden {

// How the lava in a playfield's pools moves. It spreads out from where falls run into a pool, and
// draws together to where they run out of it, along the banks between them. Lava on a slope runs
// downhill, and counts as a fall for the pools at its ends.
struct LavaFlow
{
    static constexpr float Fastest = 1.1f; // metres a second, beside a fall

    // One for each corner of the ground's cells, row by row: metres a second along x and z. Zero
    // outside lava, and in pools without a fall. Empty if nothing moves.
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::array<float, 2>> speeds;
};

LavaFlow findLavaFlow(const PlayfieldGround &ground, std::span<const WaterTriangle> water);

} // namespace neweden

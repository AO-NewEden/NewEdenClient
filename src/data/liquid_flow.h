// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "playfield_ground.h"
#include "playfield_water.h"
#include "river_ends.h"
#include "sea_map.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace neweden {

// How a liquid that lies still in the game's files moves. It spreads out from where falls run into a
// pool, and draws together to where they run out of it, along the banks between them. The same
// amount runs through all of a river, so it's fast where that is narrow. A slope runs downhill, and
// counts as a fall for the pools at its ends.
struct LiquidFlow
{
    static constexpr float FastestLava = 1.1f; // metres a second
    static constexpr float FastestWater = 2;

    // One for each corner of the ground's cells, row by row: metres a second along x and z. Zero
    // outside the liquid, and in pools without a fall. Empty if nothing moves.
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::array<float, 2>> speeds;
};

LiquidFlow findLavaFlow(const PlayfieldGround &ground, std::span<const WaterTriangle> water);

// The same for plain water. What falls bring to a river without taking it away again runs out to the
// sea or over the edge of the map. If it reaches neither, it ends up in the widest part, a lake. The
// speeds go on for a few points over the banks, so that they don't sink towards them.
//
// Ends add what the game's files don't tell. A pool that has ends to leave through only uses those.
LiquidFlow findRiverFlow(const PlayfieldGround &ground, std::span<const WaterTriangle> water,
                         const SeaMap &sea, std::span<const RiverEnd> ends = {});

} // namespace neweden

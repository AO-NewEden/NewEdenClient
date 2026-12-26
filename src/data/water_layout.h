// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "liquid_shape.h"
#include "playfield_ground.h"
#include "sea_map.h"
#include "water_bodies.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace neweden {

// A first version of a playfield's water, as a person would place it in the editor: lakes with an
// outline, rivers with a path, and falls. It's worked out once from the game's planes, when the
// playfield is imported. From then on it's the person's, and nothing here is asked again.
//
// Places are x, height and z, in the ground's coordinates.
struct LaidLake
{
    std::uint32_t kind = 0; // one of StillLiquid
    float level = 0;
    bool standsStill = false; // nothing runs in or out
    // x and z of its corners, in order. It goes round the lake on the shore, so it's larger than the
    // water; only where the water runs out does it follow the water's edge.
    std::vector<std::array<float, 2>> outline;
};

struct LaidRiver
{
    struct Point
    {
        std::array<float, 3> place{}; // in the middle of the river, at its water's level
        // The curve's control points before and after it, from the place.
        std::array<float, 3> before{};
        std::array<float, 3> after{};
        float width = 0; // metres from bank to bank
    };

    std::uint32_t kind = 0;
    float flow = 0; // cubic metres a second
    bool runsOut = false; // into the sea, or out of the playfield
    std::vector<Point> points; // from upstream down; none lies higher than the one before
};

struct LaidFall
{
    std::uint32_t kind = 0;
    std::array<float, 3> lip{}; // its middle, at the water's level
    std::array<float, 2> way{}; // that it falls in: x and z, of length 1
    float width = 0; // of its lip
    float drop = 0; // metres down to its foot
    float reach = 0; // and how far out that lies
    float flow = 0; // cubic metres a second
};

struct WaterLayout
{
    std::vector<LaidLake> lakes; // each from the highest down
    std::vector<LaidRiver> rivers;
    std::vector<LaidFall> falls;
};

struct FallOfKind
{
    std::uint32_t kind = 0;
    FallGuide guide;
};

// The sea isn't part of it. Falls of less than 3 metres are part of the river.
WaterLayout layOutWater(std::span<const WaterBody> bodies, std::span<const FallOfKind> falls,
                        const PlayfieldGround &ground, const SeaMap &sea);

} // namespace neweden

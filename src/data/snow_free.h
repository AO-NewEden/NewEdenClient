// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "playfield_ground.h"
#include "playfield_water.h"
#include "sea_map.h"

#include <cstdint>
#include <numbers>
#include <span>
#include <vector>

namespace neweden {

// How much snow a playfield's ground can have when it snows, from place to place.
//
// None lies within Reach of lava or acid that shows above the ground, or of the ground's own painted
// lava; beyond that it thickens over Fade metres. It starts a little further out than Reach, so
// that blending between two points never puts any snow inside Reach. Other liquids only keep the
// ground under them bare where they are deeper than SnowUnderWater: snow lies right up to the
// edge that shows. None lies on beaches as far as the sea's
// waves run up either (Joe decided).
struct SnowFreeMap
{
    static constexpr float Reach = 10; // metres
    static constexpr float Fade = 2; // metres
    static constexpr float CellSize = 1; // metres between two points
    // Snow lies under water shallower than this, which the ground shows through.
    static constexpr float SnowUnderWater = 0.3f; // metres
    // How far inland a wave can run up the gentlest beach.
    static constexpr float RunUpReach = 40; // metres
    // A place can be this far from the nearest marked point of a liquid's edge, and its blended
    // value comes from points up to this far away.
    static constexpr float Margin = 1.5f * std::numbers::sqrt2_v<float> * CellSize;

    // One value for each point, row by row: the point in column c, row r is at x = c * CellSize,
    // z = r * CellSize. 0 is bare ground and 255 full snow.
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> snow;

    // From 0 to 1, blended between the four points around a place, as a shader reads the map.
    float snowAt(float x, float z) const;
};

// Liquids that only mark where players leave the playfield don't count. The sea map may be empty.
SnowFreeMap findSnowFree(const PlayfieldGround &ground, std::span<const WaterTriangle> water,
                         const SeaMap &sea);

} // namespace neweden

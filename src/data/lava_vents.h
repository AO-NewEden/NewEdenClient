// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "playfield_ground.h"
#include "playfield_water.h"

#include <cstdint>
#include <span>
#include <vector>

namespace neweden {

// The hot spots in a playfield's lava pools, where it wells up yellow and now and then bursts.
//
// They are scattered over a grid, at most one in each of its cells, so that a shader can look up
// those around a place. The same playfield always has the same ones.
struct LavaVents
{
    static constexpr float Cell = 24; // metres; more than twice the largest radius, as they swell

    struct Vent
    {
        float x = 0;
        float z = 0;
        float radius = 0; // metres; 0 where a cell has none
        float chance = 0; // from 0 to 1, different for each, to time its bursts
        float level = 0; // the lava's
    };

    std::uint32_t width = 0; // cells, from x = 0
    std::uint32_t height = 0; // from z = 0
    std::vector<Vent> vents; // row by row; empty if the playfield has none at all
};

LavaVents findLavaVents(const PlayfieldGround &ground, std::span<const WaterTriangle> water);

} // namespace neweden

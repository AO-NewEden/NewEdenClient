// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "playfield_ground.h"
#include "water_bodies.h"

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace neweden {

// A waterway: the course that a body's moving water takes to where it leaves the body, as a line
// down its middle with the distance to each bank. It is what Waterways (Kasper Arnklit Frandsen,
// MIT) has drawn by hand as a curve with widths; here the game's planes and the ground tell it.
//
// Only the part where the water runs in a channel is a waterway. Where the body is wider than a
// river, it's a lake, whose plane tells its level and no more.
struct RiverPath
{
    struct Point
    {
        float x = 0;
        float z = 0;
        float level = 0; // of the water there
        std::array<float, 2> way{}; // the way it runs there: x and z, of length 1
        // Metres from the point to each bank, across the way: the left one is towards
        // (-way[1], way[0]), the right one the other way.
        float left = 0;
        float right = 0;
    };

    // How it ends: on the water of a body at about its own level, or at a large drop, where its
    // water falls.
    enum class End { Level, Drop };

    std::size_t body = 0; // whose water it is, of those given
    std::size_t spill = 0; // which of that body's spills it runs to
    std::vector<Point> points; // from upstream down, a ground cell apart
    End end = End::Level;
    float drop = 0; // metres down to the water it runs into; 0 if it runs into none
    std::optional<std::size_t> into; // the body it runs into
};

// The waterways of the bodies: one for each place that a body's water leaves it. Widest is how
// many metres from bank to bank a river may be; what is wider upstream of that is lake. LargeDrop
// is how many metres down the water below must lie for the waterway to end in a fall.
std::vector<RiverPath> findRiverPaths(std::span<const WaterBody> bodies,
                                      const PlayfieldGround &ground, float widest = 40,
                                      float largeDrop = 3);

} // namespace neweden

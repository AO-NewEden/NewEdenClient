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

// A reach of a waterway: the course that moving water takes from one place to the next, as a line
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

    // How it ends: where the river forks or another reach joins it; on the water of a body at
    // about its own level; at a large drop, where its water falls; or at the playfield's edge, where
    // it runs on out of it.
    enum class End { Junction, Level, Drop, Edge };

    std::size_t body = 0; // whose water it is, of those given
    std::vector<Point> points; // from upstream down, a ground cell apart
    std::size_t from = 0; // the network's node it begins at
    std::size_t to = 0; // and the one it ends at
    End end = End::Junction;
    std::optional<std::size_t> spill; // which of the body's spills it runs to, if it ends at one
    float drop = 0; // metres down to the water it runs into; 0 if it runs into none
    std::optional<std::size_t> into; // the body it runs into
    // The body's points at the playfield's edge that it runs out over, if it ends there: indices
    // into its points.
    std::vector<std::size_t> edge;
    // Metres a second that its water runs at, and that it leaves its end at, so that as much runs
    // through as somebody has stated; 0 for the usual speed.
    float speed = 0;
    float leaves = 0;
};

// Where reaches begin, end and meet.
struct RiverNode
{
    float x = 0;
    float z = 0;
};

// All the waterways of some bodies. A river may fork and its branches come together again:
// around an island, or over two falls into the same water below. Each stretch between two such
// places is a reach, and reaches that meet share a node.
struct RiverNetwork
{
    std::vector<RiverNode> nodes;
    std::vector<RiverPath> reaches;
};

// A body's water runs from where it comes in (where a body above spills into it, or else from its
// far end) to every place it leaves; if it spills nowhere but its planes slope, out over the
// playfield's edge where they reach that lower down, or else to where they are lowest. Level water
// that no other water runs into, and that runs into none, stands still and has no waterway. Widest is how many metres from bank to bank a river may be:
// wider water is lake, unless its planes' level has begun to fall below the body's highest, which
// is running water however wide, or it falls far down there, as over a dam. A reach is cut where it comes into lake, and only reaches that
// lead to a place where the water leaves, by themselves or through others, are waterways: the
// water between a lake's islands is none. A bank is looked for up to four times widest away.
// LargeDrop is how many metres down the water below must lie for a reach to end in a fall.
RiverNetwork findRiverNetwork(std::span<const WaterBody> bodies, const PlayfieldGround &ground,
                              float widest = 40, float largeDrop = 3);

// Square metres of water across a reach, in most places. Water farther from its middle than widest
// doesn't count.
float sectionOf(const RiverPath &reach, const PlayfieldGround &ground, float widest = 40);

} // namespace neweden

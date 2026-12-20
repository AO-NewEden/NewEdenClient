// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "object_layout.h"
#include "playfield_ground.h"
#include "playfield_water.h"

#include <cstdint>
#include <span>
#include <vector>

namespace neweden {

// What the waves need to know about the open sea around a playfield's land.
//
// The sea is water that reaches the edge of the playfield and is wide enough for waves to build up.
// Lakes, ponds and rivers are not part of it.
struct SeaMap
{
    static constexpr float NoSea = -1000; // the distance inside lakes and rivers

    struct Point
    {
        float level = 0; // of the calm sea; on land, the level at the nearest shore
        float distance = NoSea; // metres to the nearest shore, below zero on land
        float steepness = 0; // of the nearest shore: how many metres it rises for each metre inland
        float depth = 0; // of the calm sea, below zero where the ground is higher
    };

    // A place where the calm sea meets the land.
    struct Shore
    {
        float x = 0;
        float level = 0;
        float z = 0;
        float steepness = 0;
        float depth = 0; // of the sea just before the land
    };

    // One point for each corner of the playfield's cells, row by row. Empty if there is no sea.
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<Point> points;
    std::vector<Shore> shores;

    // How far the water may rise above the calm sea before it meets the underside of a static, such
    // as a dock's deck: waves never pass through one. Up to MostRise, which no wave reaches.
    static constexpr float MostRise = 8; // metres
    static constexpr float RoomCell = 1; // metres between two values
    std::uint32_t roomWidth = 0; // values are at x = column * RoomCell, z = row * RoomCell
    std::uint32_t roomHeight = 0;
    std::vector<float> room; // row by row; empty if there is no sea
};

// Statics are the playfield's placed objects. Where one stands in the water, its waterline is a
// steep shore, whatever the object is: none of them float.
SeaMap findSea(const PlayfieldGround &ground, std::span<const WaterTriangle> water,
               std::span<const PlacedModel> statics = {});

} // namespace neweden

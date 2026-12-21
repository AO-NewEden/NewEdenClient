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

    // How far the waves raise the sea at the shore, at most. The sea runs up the land only where
    // the land between is lower than that: never into a hollow behind higher ground or a static.
    // surf.gdshaderinc keeps its run-up below it.
    static constexpr float MostRunUp = 1; // metres

    struct Point
    {
        float level = 0; // of the calm sea; on land, the level at the nearest shore
        float distance = NoSea; // metres to the nearest shore, below zero on land
        float impact = 0; // how hard waves hit the nearest shore: its steepness times its energy
        float depth = 0; // of the calm sea, below zero where the ground is higher
    };

    // A place where the calm sea meets the land.
    struct Shore
    {
        float x = 0;
        float level = 0;
        float z = 0;
        float steepness = 0; // how many metres it rises for each metre inland
        float depth = 0; // of the sea just before the land
        // The share of the waves' force that reaches it, from 1 where deep water runs right up to
        // it to almost 0 at the end of a long shallow approach, where the waves have broken and
        // the sea floor's friction has used them up.
        float energy = 1;
    };

    // Waves break in water shallower than this, and lose their force over this far of it.
    static constexpr float BreakingDepth = 2.5f; // metres, as surf.gdshaderinc breaks its waves
    static constexpr float FrictionLength = 20; // metres for the force to fall to about a third

    // One point for each corner of the playfield's cells, row by row. Empty if there is no sea.
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    float cellSize = 0; // metres between two points
    std::vector<Point> points;
    std::vector<Shore> shores;

    // Whether a place on land or in the sea is less than this many metres from the sea.
    bool isNear(float x, float z, float reach) const;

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

// Where waves throw up spray: one source for each group of steep shores close together, such as
// a rock or a stretch of cliff, so that a wave crest hitting it throws up one spray.
struct SpraySource
{
    // Spray starts at 55 degrees and is at its fullest from 70 (Joe decided).
    static constexpr float LeastSteepness = 1.428f; // tan 55 degrees
    static constexpr float FullSteepness = 2.747f; // tan 70 degrees
    // Metres from a source's first shore to its others: enough for a rock of a few metres, whose
    // shores lie on the sea map's grid around it.
    static constexpr float Reach = 10;

    float x = 0; // its middle
    float level = 0;
    float z = 0;
    float strength = 0; // of its hardest hit shore, from 0 to 1: steepness and energy
    std::vector<std::size_t> shores; // indexes into SeaMap::shores
};

// Leaves out shores that are too gentle, or that the waves reach with less than leastStrength.
std::vector<SpraySource> findSpraySources(const SeaMap &sea, float leastStrength);

} // namespace neweden

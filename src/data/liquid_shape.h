// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "playfield_ground.h"
#include "playfield_water.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace neweden {

// A corner of the surface that a liquid is drawn with, in the ground's coordinates.
struct LiquidCorner
{
    std::array<float, 3> place{};
    std::array<float, 3> normal{0, 1, 0};
    std::array<float, 2> way{}; // the direction the nearest fall runs in; zero far from any
    // How much it looks like falling liquid. It begins some metres before the lip, reaches 1 on the
    // fall, and ends some metres beyond its foot.
    float fall = 0;
    float splash = 0; // 1 where a fall lands in a pool and churns it up, sinking to 0 around it
    bool isMoved = false; // whether it lies above or below the flat pool it belongs to
};

// All of a playfield's liquid of one kind as one surface, three corners for each triangle. The kind
// is the type that lies still.
//
// The game has falls and pools as separate flat pieces, which meet in straight creases. Here a pool
// bends over into a fall, and a fall runs out into a pool. Falls of other kinds count for a pool too,
// but water never mixes with lava.
//
// Falls can be far wider than the channel they run down, and hidden in the ground beside it. With
// the ground, only the part that shows counts as the fall, and it runs over ground that would hide
// it if it lies just below.
std::vector<LiquidCorner> buildLiquidShape(std::span<const WaterTriangle> water,
                                           std::uint32_t still,
                                           const PlayfieldGround *ground = nullptr);

// Where a fall runs into a pool: a line from one end to the other.
struct FallFoot
{
    std::array<float, 3> from{};
    std::array<float, 3> to{};
    std::array<float, 2> way{}; // that the fall runs in
    float height = 0; // of the fall
    float level = 0; // of the pool; the line lies on the bulge that the fall makes there
};

// Only those of falls that end in a pool of this kind.
std::vector<FallFoot> findFallFeet(std::span<const WaterTriangle> water, std::uint32_t still,
                                   const PlayfieldGround *ground = nullptr);

// What the particles of a falling liquid follow: the way it runs, the shape it runs down and where
// it lands. Along and across are metres in the way's directions from the map's corner, so a place is
// way * along + (-way[1], way[0]) * across, in x and z.
struct FallGuide
{
    struct Width
    {
        float along = 0;
        float left = 0; // across
        float right = 0;
    };

    std::array<float, 2> way{};
    std::vector<std::array<float, 2>> profile; // along, and the height there, from its lip down
    std::vector<Width> widths; // from its lip down
    std::optional<float> poolLevel; // of the pool it runs into, if it runs into one
};

// Every fall that runs into or out of a pool of this kind.
std::vector<FallGuide> findFallGuides(std::span<const WaterTriangle> water, std::uint32_t still,
                                      const PlayfieldGround *ground = nullptr);

// Some streams down a slope are marked as water that lies still. Returns the same water with those
// marked as falling. Lava is left as it is.
std::vector<WaterTriangle> markSteepWater(std::span<const WaterTriangle> water);

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "liquid_shape.h"
#include "river_grid.h"
#include "shallow_water.h"

#include <optional>
#include <span>
#include <vector>

namespace neweden {

// The water that comes over one strip of a fall's lip, Width metres of it.
struct LipFlow
{
    static constexpr float Width = 0.5f;

    float across = 0; // of the strip's middle, as FallGuide has it
    float level = 0; // of its surface
    float depth = 0; // metres; 0 where no water comes
    float along = 0; // how fast it runs, metres a second: on the fall's way, never back,
    float aside = 0; // and across it
};

// Cubic metres of water a second.
double dischargeOf(std::span<const LipFlow> flow);

// How fast the water that comes over runs along the fall's way, on the whole; still water beside it
// doesn't count. 0 if none comes.
float speedOf(std::span<const LipFlow> flow);

// Where a river's simulated water comes to the edge that it falls over. The river sinks towards its
// falls, so that this is lower than the game's plane there, and the edge is the ground's own.
struct FallLip
{
    // From left to right, with no strip left out: the river's whole depth, as it runs just before
    // the drop pulls it down.
    std::vector<LipFlow> flow;
    float along = 0; // on the fall's way, as FallGuide has it
    float left = 0; // across: how wide the water is there
    float right = 0;
    float level = 0; // of its surface
};

// The water has the grid's cells, row by row, once the river runs. Nothing if the river doesn't
// come to the fall.
std::optional<FallLip> findFallLip(const FallGuide &fall, const RiverGrid &grid,
                                   std::span<const ShallowWater::Cell> water);

// The fall from that lip: down in the curve that water falls in at its speed, and on to the pool.
FallGuide fallFrom(const FallGuide &fall, const FallLip &lip);

// The level of the grid's own water where the fall comes down: it can stand higher than the game's
// plane there, and higher in some places than in others.
struct PoolLevel
{
    float average = 0;
    float highest = 0;
};

// Nothing if there's none of that water there.
std::optional<PoolLevel> poolUnder(const RiverGrid &grid, const FallGuide &fall);

// Lets a fall's water into the river that it lands in, on the cells that it comes down on: so many
// cubic metres a second. Returns whether it lands in the grid's own water.
bool pourFall(RiverGrid &grid, const FallGuide &fall, double discharge);

} // namespace neweden

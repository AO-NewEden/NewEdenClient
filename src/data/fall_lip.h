// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "liquid_shape.h"
#include "river_grid.h"
#include "shallow_water.h"

#include <optional>
#include <span>

namespace neweden {

// Where a river's simulated water comes to the edge that it falls over. The river sinks towards its
// falls, so that this is lower than the game's plane there, and the edge is the ground's own.
struct FallLip
{
    float along = 0; // on the fall's way, as FallGuide has it
    float left = 0; // across: how wide the water is there
    float right = 0;
    float level = 0; // of its surface
};

// The water has the grid's cells, row by row, once the river runs. Nothing if the river doesn't
// come to the fall.
std::optional<FallLip> findFallLip(const FallGuide &fall, const RiverGrid &grid,
                                   std::span<const ShallowWater::Cell> water);

// The fall from that lip: down in the curve that water falls in, and on to the pool.
FallGuide fallFrom(const FallGuide &fall, const FallLip &lip);

} // namespace neweden

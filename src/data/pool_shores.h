// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "playfield_ground.h"
#include "playfield_water.h"
#include "sea_map.h"

#include <span>
#include <vector>

namespace neweden {

// Some pools of the original stop short of their shore: the ground dips below their level for some
// metres before the water begins, and shows bare beside it. Returns triangles that fill that ground
// with the pool's liquid at the pool's level, as far as it lies below that level and up to
// ShoreReach from the pool, cut around every triangle of water so that none overlap.
//
// Lava and the sea, whose waves have their own shores, are left as they are.
std::vector<WaterTriangle> fillPoolShores(const PlayfieldGround &ground,
                                          std::span<const WaterTriangle> water, const SeaMap &sea);

constexpr float ShoreReach = 30; // metres

} // namespace neweden

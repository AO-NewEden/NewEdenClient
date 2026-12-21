// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "playfield_ground.h"
#include "playfield_water.h"

#include <array>
#include <span>
#include <vector>

namespace neweden {

// Places just above a playfield's toxic liquid, x, height and z, for lights that make its shores
// glow. They are spread along the shores, at most one in each square of a grid. The middle of a
// large pool has none, as there is nothing to light.
std::vector<std::array<float, 3>> findToxicGlow(const PlayfieldGround &ground,
                                                std::span<const WaterTriangle> water);

} // namespace neweden

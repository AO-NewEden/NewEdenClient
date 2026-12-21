// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstdint>
#include <span>

namespace neweden {

// A place where a river comes into a pool or leaves it, that the game's files don't tell: at the edge
// of the map, or at a pipe under a road, which takes it from one pool to the next.
struct RiverEnd
{
    float x = 0;
    float z = 0;
    bool enters = false;
};

// Those of a playfield, none for most of them.
std::span<const RiverEnd> riverEnds(std::uint32_t playfield);

} // namespace neweden

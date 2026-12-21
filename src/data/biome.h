// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstdint>

namespace neweden {

// What kind of land a playfield is. All of a playfield is the same one.
enum class Biome {
    Green, // forests, meadows, and everything that isn't listed
    Desert,
    Swamp,
    Mountain, // forests between peaks, with dark lakes
};

Biome biomeOf(std::uint32_t playfield);

// Whether a playfield has no sea, though its water looks like one to findSea(): a lake that
// continues in the next playfield.
bool isInland(std::uint32_t playfield);

// Whether a liquid mirrors the land around it: swamp water does anywhere. Plain, brown and blue green
// water in a desert are dark, calm lakes, and so is plain water in swamps and in the mountains. The
// type is a WaterTriangle's. The sea never does, though it's plain water.
bool mirrorsLand(Biome biome, std::uint32_t liquidType);

} // namespace neweden

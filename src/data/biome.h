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

// Whether a playfield has no sea, though its water looks like one to findSea(): a lake or a river
// that continues in the next playfield.
bool isInland(std::uint32_t playfield);

// How a playfield's plain water looks. Most have that of their biome.
enum class PlainWater {
    OfBiome,
    Muddy, // rivers and falls that are brown from what they carry
    Brown, // the same, but the eye still sees some way into it
    Blue, // clear lakes with a light wind on them
};

PlainWater plainWaterOf(std::uint32_t playfield);

// Whether a liquid mirrors the land around it: plain, swamp and blue green water do, and the brown
// water of deserts. The type is a WaterTriangle's. The sea never does, though it's plain water.
bool mirrorsLand(Biome biome, std::uint32_t liquidType);

} // namespace neweden

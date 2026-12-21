// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstdint>

namespace neweden {

// What an aurora looks like. The order is that of the tables in aurora.gdshaderinc.
enum class AuroraKind {
    Ribbons, // green, and wound across the sky
    Curtains, // green, and tall
    Fan, // pink rays that spread from a pale yellow foot
    Violet, // violet rays above a green foot
    Crimson, // the same in crimson
};

struct Aurora
{
    float strength = 0; // from 0 to 1
    AuroraKind kind = AuroraKind::Ribbons;
    float shape = 0; // from 0 to 1, a different one each night, so that no two look the same
};

constexpr int AuroraKinds = 5;
constexpr double AuroraChance = 0.1; // of each night

// Time is what the player's own clock shows, as for skyAt(). An aurora lasts from dusk to dawn. Each
// night has its own, so everyone who comes to that night sees the same.
Aurora auroraAt(double time);

// Whether a playfield ever has them.
bool hasAurorae(std::uint32_t playfield);

} // namespace neweden

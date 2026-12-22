// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "cirrus_map.h"

#include <array>

namespace neweden {

// The weather in Rubi-Ka's deserts, the same in all of them. It never rains there.
struct DesertWeather
{
    float cirrus = 0; // how well the thin, high clouds show, from 0 to 1
    CirrusKind kind = CirrusKind::Bands; // of the clouds
    float storm = 0; // how hard a sand storm blows, from 0 to 1
    // How far the wind has carried the clouds: east and north, in turns of their pattern, 0 to 1.
    std::array<float, 2> drift{};
};

namespace Weather {
constexpr double StormSlot = 20 * 60; // seconds; a storm fills one of these
constexpr double StormChance = 0.05; // of each slot
constexpr double CloudSlot = 60 * 60; // the same for the clouds; without them the sky is clear
constexpr double CloudChance = 0.03;
constexpr double BandShare = 2.0 / 3; // of the clouds; the others are feathers
constexpr double SnowSlot = 30 * 60; // seconds; a spell of snowfall fills one of these
constexpr double SnowChance = 0.5; // of each slot, when the white Christmas is on
} // namespace Weather

// Time is universal time, in seconds since the start of 1970. The weather follows from it alone, so
// everyone has the same at the same moment, whatever their own clock shows.
DesertWeather desertWeatherAt(double time);

// How hard snow falls during the white Christmas, from 0 to 1, the same everywhere: in spells that
// build up and die away, with clear weather between them. The snow that lies stays either way.
float snowfallAt(double time);

} // namespace neweden

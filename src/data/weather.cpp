// SPDX-License-Identifier: GPL-3.0-only
#include "weather.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace neweden {

namespace {

constexpr double BuildUp = 3 * 60; // seconds
constexpr double Settling = 5 * 60;

constexpr double CloudsForm = 10 * 60; // and as long to melt away

// A number from 0 to 1 that looks random, but is the same on every computer: splitmix64, which only
// uses whole numbers.
double chance(std::int64_t slot, std::uint64_t what)
{
    std::uint64_t mixed = std::uint64_t(slot) * 0x9e3779b97f4a7c15u + what;
    mixed = (mixed ^ (mixed >> 30)) * 0xbf58476d1ce4e5b9u;
    mixed = (mixed ^ (mixed >> 27)) * 0x94d049bb133111ebu;
    mixed ^= mixed >> 31;
    return double(mixed >> 11) / double(std::uint64_t(1) << 53);
}

double smooth(double part)
{
    part = std::clamp(part, 0.0, 1.0);
    return part * part * (3 - 2 * part);
}

// How strong something is that has a chance to happen in each slot. It fills its slot: it grows from
// nothing, and is gone at the end.
float strengthAt(double time, double slot, double likely, double grows, double fades,
                 std::uint64_t what)
{
    const double number = std::floor(time / slot);
    if (chance(std::int64_t(number), what) >= likely)
        return 0;
    const double since = time - number * slot;
    return float(smooth(since / grows) * smooth((slot - since) / fades));
}

float turned(double time, double length)
{
    const double turns = time / length;
    return float(turns - std::floor(turns));
}

} // namespace

DesertWeather desertWeatherAt(double time)
{
    constexpr std::uint64_t Storms = 0x73746f726d73;
    constexpr std::uint64_t Clouds = 0x636c6f756473;
    DesertWeather result;
    result.storm = strengthAt(time, Weather::StormSlot, Weather::StormChance, BuildUp, Settling,
                              Storms);
    result.cirrus = strengthAt(time, Weather::CloudSlot, Weather::CloudChance, CloudsForm,
                               CloudsForm, Clouds);
    constexpr std::uint64_t Kinds = 0x6b696e6473;
    const auto cloudSlot = std::int64_t(std::floor(time / Weather::CloudSlot));
    result.kind = chance(cloudSlot, Kinds) < Weather::BandShare ? CirrusKind::Bands
                                                                : CirrusKind::Feathers;
    result.drift = {turned(time, 48 * 60), turned(time, 170 * 60)};
    return result;
}

} // namespace neweden

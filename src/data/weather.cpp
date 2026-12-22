// SPDX-License-Identifier: GPL-3.0-only
#include "weather.h"

#include "chance.h"

#include <cmath>
#include <cstdint>

namespace neweden {

namespace {

constexpr double BuildUp = 3 * 60; // seconds
constexpr double Settling = 5 * 60;

constexpr double CloudsForm = 10 * 60; // and as long to melt away

constexpr double SnowBuilds = 5 * 60; // seconds; and as long to die away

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

float snowfallAt(double time)
{
    constexpr std::uint64_t Snow = 0x736e6f77;
    return strengthAt(time, Weather::SnowSlot, Weather::SnowChance, SnowBuilds, SnowBuilds, Snow);
}

} // namespace neweden

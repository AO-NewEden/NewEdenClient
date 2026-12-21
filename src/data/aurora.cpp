// SPDX-License-Identifier: GPL-3.0-only
#include "aurora.h"

#include "chance.h"
#include "sky_motion.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace neweden {

namespace {

constexpr double Sunset = SkyMotion::DayLength / 2; // seconds after the sunrise
constexpr double Grows = 25 * 60; // seconds, and as long to fade away

} // namespace

Aurora auroraAt(double time)
{
    constexpr std::uint64_t Nights = 0x6175726f7261;
    constexpr std::uint64_t Kinds = 0x6875657321;
    constexpr std::uint64_t Shapes = 0x736861706573;
    const double number = std::floor(time / SkyMotion::DayLength);
    const auto night = std::int64_t(number);
    const double since = time - number * SkyMotion::DayLength;
    Aurora result;
    result.kind = AuroraKind(std::min(int(chance(night, Kinds) * AuroraKinds), AuroraKinds - 1));
    result.shape = float(chance(night, Shapes));
    if (chance(night, Nights) < AuroraChance)
        result.strength = float(smooth((since - Sunset) / Grows)
                                * smooth((SkyMotion::DayLength - since) / Grows));
    return result;
}

bool hasAurorae(std::uint32_t playfield)
{
    constexpr std::array<std::uint32_t, 5> Playfields{
            505, // Avalon
            560, // Mort
            570, // Perpetual Wastelands
            6101, // Three Craters West
            6102, // Three Craters East
    };
    return std::ranges::find(Playfields, playfield) != Playfields.end();
}

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#include "weather.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace neweden;
using Catch::Approx;

namespace {

constexpr double Day = 24 * 3600;
constexpr double Start = 20000 * Day;

} // namespace

TEST_CASE("Sand storms blow in as many slots as their chance says")
{
    constexpr int Slots = 50000;
    int storms = 0;
    for (int i = 0; i < Slots; ++i)
        storms += desertWeatherAt(Start + (i + 0.5) * Weather::StormSlot).storm > 0;
    CHECK(double(storms) / Slots == Approx(Weather::StormChance).margin(0.005));
}

TEST_CASE("A sand storm builds up from nothing, blows at full strength, and settles")
{
    int seen = 0;
    for (int i = 0; i < 500; ++i) {
        const double begin = Start + i * Weather::StormSlot;
        if (desertWeatherAt(begin + Weather::StormSlot / 2).storm == 0)
            continue;
        ++seen;
        CHECK(desertWeatherAt(begin).storm == Approx(0).margin(1e-4));
        CHECK(desertWeatherAt(begin + Weather::StormSlot / 2).storm == Approx(1));
        CHECK(desertWeatherAt(begin + Weather::StormSlot - 0.01).storm == Approx(0).margin(1e-4));
    }
    CHECK(seen > 0);
}

TEST_CASE("Cirrus clouds come in as many slots as their chance says, and otherwise the sky is clear")
{
    constexpr int Slots = 100000;
    int cloudy = 0;
    int bands = 0;
    for (int i = 0; i < Slots; ++i) {
        const DesertWeather weather = desertWeatherAt(Start + (i + 0.5) * Weather::CloudSlot);
        CHECK((weather.cirrus == 0 || weather.cirrus == Approx(1)));
        cloudy += weather.cirrus > 0;
        bands += weather.cirrus > 0 && weather.kind == CirrusKind::Bands;
    }
    CHECK(double(cloudy) / Slots == Approx(Weather::CloudChance).margin(0.004));
    CHECK(double(bands) / cloudy == Approx(Weather::BandShare).margin(0.04));
}

TEST_CASE("Clouds don't change their kind while they show")
{
    for (int i = 0; i < 50000; ++i) {
        const double time = Start + i * 601.0;
        const DesertWeather before = desertWeatherAt(time);
        const DesertWeather after = desertWeatherAt(time + 1);
        if (before.cirrus > 0.001f && after.cirrus > 0.001f)
            CHECK(before.kind == after.kind);
    }
}

TEST_CASE("Snow falls in as many slots as its chance says, from nothing to full and back")
{
    constexpr int Slots = 50000;
    int spells = 0;
    for (int i = 0; i < Slots; ++i) {
        const double begin = Start + i * Weather::SnowSlot;
        if (snowfallAt(begin + Weather::SnowSlot / 2) == 0)
            continue;
        ++spells;
        CHECK(snowfallAt(begin) == Approx(0).margin(1e-4));
        CHECK(snowfallAt(begin + Weather::SnowSlot / 2) == Approx(1));
        CHECK(snowfallAt(begin + Weather::SnowSlot - 0.01) == Approx(0).margin(1e-4));
    }
    CHECK(double(spells) / Slots == Approx(Weather::SnowChance).margin(0.01));
}

TEST_CASE("Snowfall never changes suddenly")
{
    for (int i = 0; i < 20000; ++i) {
        const double time = Start + i * 61.0;
        CHECK(std::abs(snowfallAt(time) - snowfallAt(time + 1)) < 0.01f);
    }
}

TEST_CASE("The weather never changes suddenly")
{
    for (int i = 0; i < 20000; ++i) {
        const double time = Start + i * 61.0;
        const DesertWeather before = desertWeatherAt(time);
        const DesertWeather after = desertWeatherAt(time + 1);
        CHECK(std::abs(before.storm - after.storm) < 0.02f);
        CHECK(std::abs(before.cirrus - after.cirrus) < 0.01f);
        for (std::size_t k = 0; k < before.drift.size(); ++k) {
            const float moved = after.drift[k] - before.drift[k];
            CHECK(moved - std::floor(moved) < 0.001f);
        }
    }
}

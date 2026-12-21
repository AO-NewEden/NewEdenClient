// SPDX-License-Identifier: GPL-3.0-only
#include "aurora.h"
#include "sky_motion.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <cstddef>

using namespace neweden;
using Catch::Approx;

namespace {

constexpr double Start = 80000 * SkyMotion::DayLength;

double sunrise(int day)
{
    return Start + day * SkyMotion::DayLength;
}

} // namespace

TEST_CASE("Aurorae come in as many nights as their chance says, each kind as often as the others")
{
    constexpr int Nights = 100000;
    int seen = 0;
    std::array<int, AuroraKinds> kinds{};
    for (int i = 0; i < Nights; ++i) {
        const Aurora aurora = auroraAt(sunrise(i) + SkyMotion::DayLength * 0.75);
        if (aurora.strength == 0)
            continue;
        CHECK(aurora.strength == Approx(1));
        ++seen;
        ++kinds.at(std::size_t(aurora.kind));
    }
    CHECK(double(seen) / Nights == Approx(AuroraChance).margin(0.005));
    for (const int kind : kinds)
        CHECK(double(kind) / seen == Approx(1.0 / AuroraKinds).margin(0.02));
}

TEST_CASE("There is no aurora by day")
{
    for (int i = 0; i < 2000; ++i) {
        for (const double part : {0.0, 0.1, 0.25, 0.4, 0.5})
            CHECK(auroraAt(sunrise(i) + part * SkyMotion::DayLength).strength == 0);
    }
}

TEST_CASE("An aurora grows and fades slowly, and stays the same one all night")
{
    for (int i = 0; i < 200; ++i) {
        const Aurora middle = auroraAt(sunrise(i) + SkyMotion::DayLength * 0.75);
        for (double since = SkyMotion::DayLength / 2; since < SkyMotion::DayLength; since += 60) {
            const Aurora before = auroraAt(sunrise(i) + since);
            const Aurora after = auroraAt(sunrise(i) + since + 1);
            CHECK(std::abs(before.strength - after.strength) < 0.01f);
            CHECK(before.kind == middle.kind);
            CHECK(before.shape == middle.shape);
        }
    }
}

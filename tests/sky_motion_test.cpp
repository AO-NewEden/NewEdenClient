// SPDX-License-Identifier: GPL-3.0-only
#include "sky_motion.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <numbers>

using namespace neweden;
using Catch::Approx;

namespace {

constexpr double Hour = 3600;
constexpr double Midnight = 20000 * 24 * Hour; // of some day

float dot(const std::array<float, 3> &a, const std::array<float, 3> &b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

} // namespace

TEST_CASE("The large sun rises in the east at midnight, and every six hours after that")
{
    for (const double hour : {0, 6, 12, 18, 24}) {
        const auto sun = skyAt(Midnight + hour * Hour).largeSun;
        CHECK(sun[0] == Approx(1).margin(1e-4));
        CHECK(sun[1] == Approx(0).margin(1e-4));
        CHECK(skyAt(Midnight + (hour + 0.1) * Hour).largeSun[1] > 0);
    }
}

TEST_CASE("The large sun sets in the west after three hours, for three hours of night")
{
    for (const double hour : {3, 9, 15, 21}) {
        CHECK(skyAt(Midnight + hour * Hour).largeSun[0] == Approx(-1).margin(1e-4));
        for (const double later : {0.1, 1.5, 2.9})
            CHECK(skyAt(Midnight + (hour + later) * Hour).largeSun[1] < 0);
    }
}

TEST_CASE("The large sun is highest in the south, in the middle of the day")
{
    const auto noon = skyAt(Midnight + 1.5 * Hour).largeSun;
    CHECK(noon[0] == Approx(0).margin(1e-4));
    CHECK(noon[2] < 0);
    CHECK(noon[1] > skyAt(Midnight + 1.4 * Hour).largeSun[1]);
    CHECK(noon[1] > skyAt(Midnight + 1.6 * Hour).largeSun[1]);
}

TEST_CASE("Everything in the sky stays near the plane of the equator")
{
    const double latitude = SkyMotion::Latitude * std::numbers::pi / 180;
    const std::array<float, 3> pole{0, float(std::sin(latitude)), float(std::cos(latitude))};
    for (int i = 0; i < 500; ++i) {
        const SkyState sky = skyAt(Midnight + i * 1.3 * Hour);
        CHECK(dot(sky.largeSun, pole) == Approx(0).margin(1e-4));
        CHECK(dot(sky.smallSun, pole) == Approx(0).margin(1e-4));
        for (const auto &moon : sky.moons) {
            CHECK(dot(moon, moon) == Approx(1).margin(1e-4));
            CHECK(std::abs(dot(moon, pole)) < 0.1f); // they are near enough to be seen from the side
        }
    }
}

TEST_CASE("The moons and the small sun move on their own")
{
    // A day later the large sun is back at the same place, and nothing else is.
    const SkyState before = skyAt(Midnight + Hour);
    const SkyState after = skyAt(Midnight + Hour + SkyMotion::DayLength);
    CHECK(dot(before.largeSun, after.largeSun) == Approx(1).margin(1e-4));
    CHECK(dot(before.smallSun, after.smallSun) < 0.9999f);
    for (std::size_t i = 0; i < before.moons.size(); ++i) {
        CHECK(dot(before.moons[i], after.moons[i]) < 0.99f);
        for (std::size_t j = 0; j < i; ++j)
            CHECK(std::abs(dot(before.moons[i], before.moons[j])
                           - dot(after.moons[i], after.moons[j])) > 0.001f);
    }
}

TEST_CASE("Each sun is up alone at times, both are at others, and some of the night is dark")
{
    std::array<int, 4> seen{};
    constexpr int Steps = 2000;
    for (int i = 0; i < Steps; ++i) {
        const SkyState sky = skyAt(Midnight + i * 0.17 * Hour);
        ++seen.at(std::size_t(sky.largeSun[1] > 0) + 2 * std::size_t(sky.smallSun[1] > 0));
    }
    for (const int times : seen)
        CHECK(double(times) / Steps == Approx(0.25).margin(0.03));
}

TEST_CASE("Nothing in the sky jumps, also not at midnight or sunrise")
{
    for (int i = -300; i < 300; ++i) {
        const SkyState before = skyAt(Midnight + i * 97.0);
        const SkyState after = skyAt(Midnight + i * 97.0 + 1);
        CHECK(dot(before.largeSun, after.largeSun) > 0.99999f);
        CHECK(dot(before.smallSun, after.smallSun) > 0.99999f);
        for (std::size_t k = 0; k < before.moons.size(); ++k)
            CHECK(dot(before.moons[k], after.moons[k]) > 0.99999f);
    }
}

TEST_CASE("A moon in front of a sun covers it")
{
    const std::array<float, 3> sun{1, 0, 0};
    const std::array<float, 3> away{-1, 0, 0};
    const auto at = [](float degrees) {
        const float angle = degrees * std::numbers::pi_v<float> / 180;
        return std::array<float, 3>{std::cos(angle), std::sin(angle), 0};
    };
    CHECK(uncovered(sun, 2, {away, away, away}) == 1);
    CHECK(uncovered(sun, 2, {at(0), away, away}) == 0);
    for (std::size_t i = 0; i < SkyMotion::MoonRadii.size(); ++i) {
        const float radius = SkyMotion::MoonRadii[i];
        std::array<std::array<float, 3>, 3> moons{away, away, away};
        moons[i] = at(radius);
        CHECK(uncovered(sun, 2, moons) == Approx(0.5).margin(0.01)); // its edge is in the middle
        moons[i] = at(radius + 2.1f);
        CHECK(uncovered(sun, 2, moons) == Approx(1).margin(1e-4));
    }
}

TEST_CASE("Every moon passes in front of the large sun now and then, but not on most days")
{
    int days = 0;
    int eclipses = 0;
    std::array<bool, 3> seen{};
    for (double time = Midnight; time < Midnight + 60 * 24 * Hour; time += 600) {
        const SkyState sky = skyAt(time);
        if (sky.largeSun[1] < 0.1f)
            continue;
        ++days;
        for (std::size_t i = 0; i < sky.moons.size(); ++i) {
            std::array<std::array<float, 3>, 3> alone{};
            alone.fill({-sky.largeSun[0], -sky.largeSun[1], -sky.largeSun[2]});
            alone[i] = sky.moons[i];
            // A moon smaller than the sun can't hide most of it, only pass in front.
            seen[i] = seen[i] || uncovered(sky.largeSun, SkyMotion::LargeSunRadius, alone) < 0.9f;
        }
        eclipses += uncovered(sky.largeSun, SkyMotion::LargeSunRadius, sky.moons) < 0.5f;
    }
    CHECK(seen == std::array<bool, 3>{true, true, true});
    CHECK(eclipses < days / 4);
}

TEST_CASE("Inner rings overtake outer ones")
{
    const SkyState before = skyAt(Midnight);
    const SkyState after = skyAt(Midnight + 60);
    const auto moved = [&](std::size_t i) {
        const float turn = after.ringTurns[i] - before.ringTurns[i];
        return turn - std::floor(turn);
    };
    CHECK(moved(0) > moved(1));
    CHECK(moved(1) > moved(2));
    CHECK(moved(2) > 0);
}

TEST_CASE("Every ring turns fast enough to see it move")
{
    constexpr double Seconds = 10;
    constexpr float LeastDegreesASecond = 0.1f; // Joe: "spinning fast enough to see in real time"
    const SkyState before = skyAt(Midnight);
    const SkyState after = skyAt(Midnight + Seconds);
    for (std::size_t i = 0; i < before.ringTurns.size(); ++i) {
        float turn = after.ringTurns[i] - before.ringTurns[i];
        turn -= std::floor(turn);
        CHECK(turn * 360 / float(Seconds) >= LeastDegreesASecond);
    }
}

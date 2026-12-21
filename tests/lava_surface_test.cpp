// SPDX-License-Identifier: GPL-3.0-only
#include "lava_surface.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <map>

using namespace neweden;
using Catch::Approx;

namespace {

constexpr std::uint32_t Still = StillLiquid::Lava;
constexpr std::uint32_t Falling = StillLiquid::Lava + 1;

// A pool at height 30, a fall 10 metres wide that runs east from x = 100 to 120, and a pool at 10.
const std::vector<WaterTriangle> Lava{
        {Still, {{{0, 30, 0}, {100, 30, 0}, {100, 30, 100}}}},
        {Still, {{{0, 30, 0}, {100, 30, 100}, {0, 30, 100}}}},
        {Falling, {{{100, 30, 45}, {100, 30, 55}, {120, 10, 45}}}},
        {Falling, {{{120, 10, 45}, {100, 30, 55}, {120, 10, 55}}}},
        {Still, {{{120, 10, 0}, {220, 10, 0}, {220, 10, 100}}}},
        {Still, {{{120, 10, 0}, {220, 10, 100}, {120, 10, 100}}}},
};

float areaAcross(std::span<const LavaCorner> corners)
{
    float area = 0;
    for (std::size_t i = 0; i + 2 < corners.size(); i += 3) {
        const auto &a = corners[i].place, &b = corners[i + 1].place, &c = corners[i + 2].place;
        area += std::abs((b[0] - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (b[2] - a[2])) / 2;
    }
    return area;
}

} // namespace

TEST_CASE("Lava bends over the lip and runs out at the foot, without gaps")
{
    const std::vector<LavaCorner> surface = buildLavaSurface(Lava);
    REQUIRE(surface.size() % 3 == 0);
    CHECK(areaAcross(surface) == Approx(10000 + 200 + 10000).epsilon(0.001));

    std::map<std::pair<float, float>, float> heights;
    for (const LavaCorner &corner : surface) {
        const auto &[x, y, z] = corner.place;
        CHECK(std::hypot(corner.normal[0], corner.normal[1], corner.normal[2]) == Approx(1));
        // Every piece that has a corner here puts it at the same height.
        const auto [other, added] = heights.try_emplace({x, z}, y);
        if (!added)
            CHECK(y == Approx(other->second).margin(0.01));
        if (z >= 45 && z <= 55 && x >= 99.9f && x <= 100.1f) {
            CHECK(y < 29.8f); // the lip is worn down
            CHECK(corner.normal[0] > 0.2f);
        }
        if (z >= 45 && z <= 55 && x >= 119.9f && x <= 120.1f)
            CHECK(y > 10.2f); // the foot is filled up
        if (x < 80)
            CHECK(y == 30);
        if (x > 140)
            CHECK(y == 10);
    }
}

TEST_CASE("A fall's look fades out in the pools it joins")
{
    for (const LavaCorner &corner : buildLavaSurface(Lava)) {
        const float x = corner.place[0];
        if (x > 112 && x < 120)
            CHECK(corner.fall == Approx(1));
        const float z = corner.place[2];
        if (std::abs(x - 100) < 0.1f && z >= 45 && z <= 55) { // changing over at the lip
            CHECK(corner.fall > 0.2f);
            CHECK(corner.fall < 0.8f);
        }
        if (x < 85 || x > 135)
            CHECK(corner.fall == 0);
        if (corner.fall > 0)
            CHECK(corner.way == std::array<float, 2>{1, 0});
    }
}

TEST_CASE("A fall churns up the pool that it lands in, not the one it leaves")
{
    float most = 0;
    for (const LavaCorner &corner : buildLavaSurface(Lava)) {
        const auto &[x, y, z] = corner.place;
        if (x < 105 || x > 135 || z < 35 || z > 65)
            CHECK(corner.splash == 0);
        if (x > 122)
            most = std::max(most, corner.splash);
    }
    CHECK(most > 0.7f);
}

TEST_CASE("Only falls that end in a pool have a foot there")
{
    const auto feet = findLavaFallFeet(Lava);
    REQUIRE(feet.size() == 1);
    for (const auto &end : feet[0]) {
        CHECK(end[0] >= 120);
        CHECK(end[0] < 124);
        CHECK(end[1] == Approx(10).margin(1));
    }
    CHECK(std::abs(feet[0][0][2] - feet[0][1][2]) == Approx(10));
    CHECK(findLavaFallFeet(std::span(Lava).first(4)).empty());
}

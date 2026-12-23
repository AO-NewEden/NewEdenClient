// SPDX-License-Identifier: GPL-3.0-only
#include "liquid_shape.h"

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

float areaAcross(std::span<const LiquidCorner> corners)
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
    const std::vector<LiquidCorner> surface = buildLiquidShape(Lava, Still);
    REQUIRE(surface.size() % 3 == 0);
    CHECK(areaAcross(surface) == Approx(10000 + 200 + 10000).epsilon(0.001));

    std::map<std::pair<float, float>, float> heights;
    for (const LiquidCorner &corner : surface) {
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
        if (x < 80 || x > 140)
            CHECK_FALSE(corner.isMoved);
        if (y != 30 && y != 10 && std::abs(y - 30) > 0.02f && std::abs(y - 10) > 0.02f)
            CHECK(corner.isMoved);
    }
}

TEST_CASE("A fall's look fades out in the pools it joins")
{
    for (const LiquidCorner &corner : buildLiquidShape(Lava, Still)) {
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

TEST_CASE("A fall's guide runs downhill from its lip, over its width, into its pool")
{
    const std::vector<FallGuide> guides = findFallGuides(Lava, Still);
    REQUIRE(guides.size() == 1);
    const FallGuide &guide = guides[0];
    CHECK(guide.way == std::array<float, 2>{1, 0});
    REQUIRE(guide.profile.size() >= 2);
    for (std::size_t i = 1; i < guide.profile.size(); ++i) {
        CHECK(guide.profile[i][0] > guide.profile[i - 1][0]);
        CHECK(guide.profile[i][1] <= guide.profile[i - 1][1]);
    }
    CHECK(guide.profile.front()[0] == Approx(100).margin(0.5));
    CHECK(guide.profile.front()[1] == Approx(30));
    CHECK(guide.profile.back()[0] == Approx(120).margin(0.5));
    CHECK(guide.profile.back()[1] == Approx(10));
    REQUIRE_FALSE(guide.widths.empty());
    for (const FallGuide::Width &width : guide.widths) {
        CHECK(width.left == Approx(45).margin(0.5));
        CHECK(width.right == Approx(55).margin(0.5));
    }
    REQUIRE(guide.poolLevel);
    CHECK(*guide.poolLevel == Approx(10));
}

TEST_CASE("A fall that runs into no pool has no pool level")
{
    const std::vector<WaterTriangle> lip(Lava.begin(), Lava.begin() + 4);
    const std::vector<FallGuide> guides = findFallGuides(lip, Still);
    REQUIRE(guides.size() == 1);
    CHECK_FALSE(guides[0].poolLevel);
}

TEST_CASE("A fall churns up the pool that it lands in, not the one it leaves")
{
    float most = 0;
    for (const LiquidCorner &corner : buildLiquidShape(Lava, Still)) {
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
    const auto feet = findFallFeet(Lava, Still);
    REQUIRE(feet.size() == 1);
    for (const auto &end : {feet[0].from, feet[0].to}) {
        CHECK(end[0] >= 120);
        CHECK(end[0] < 124);
        CHECK(end[1] == Approx(10).margin(1));
    }
    CHECK(std::abs(feet[0].from[2] - feet[0].to[2]) == Approx(10));
    CHECK(feet[0].way == std::array<float, 2>{1, 0});
    CHECK(feet[0].height == Approx(20));
    CHECK(feet[0].level == Approx(10));
    CHECK(findFallFeet(std::span(Lava).first(4), Still).empty());
}

TEST_CASE("Only the part of a fall that shows above the ground counts")
{
    // Cells of 5 metres. The channel is where z lies between 45 and 50; beside it the ground is high.
    PlayfieldGround ground;
    ground.cellsAcross = 60;
    ground.cellsDown = 20;
    ground.cellSize = 5;
    ground.gridWidth = 61;
    ground.gridHeight = 21;
    for (std::uint32_t row = 0; row <= 20; ++row) {
        for (std::uint32_t column = 0; column <= 60; ++column)
            ground.heights.push_back(row == 9 || row == 10 ? 0.0f : 500.0f);
    }
    const auto feet = findFallFeet(Lava, Still, &ground);
    REQUIRE(feet.size() == 1);
    const auto [low, high] = std::minmax(feet[0].from[2], feet[0].to[2]);
    CHECK(low == Approx(45).margin(0.6));
    CHECK(high == Approx(50).margin(0.6));
    for (const LiquidCorner &corner : buildLiquidShape(Lava, Still, &ground)) {
        if (corner.place[2] > 53 && std::abs(corner.place[0] - 120) < 0.1f)
            CHECK(corner.place[1] == Approx(10)); // not filled up where it doesn't show
    }
}

TEST_CASE("A pool that goes on under a fall meets it without a gap")
{
    std::vector<WaterTriangle> water(Lava.begin(), Lava.begin() + 4);
    water.push_back({Still, {{{90, 10, 0}, {220, 10, 0}, {220, 10, 100}}}});
    water.push_back({Still, {{{90, 10, 0}, {220, 10, 100}, {90, 10, 100}}}});
    for (const LiquidCorner &corner : buildLiquidShape(water, Still)) {
        const auto &[x, y, z] = corner.place;
        if (z < 45 || z > 55 || y > 15)
            continue;
        if (x > 118.5f && x < 120.5f) // just behind the foot, and at it
            CHECK(y > 10.5f);
        if (x > 110 && x < 114)
            CHECK(y < 10.5f); // it is level again, and stays below the fall
    }
}

TEST_CASE("Water that follows the ground joins both pools without gaps")
{
    // The bed lies a metre below the pools and the fall, and rises to both sides of it.
    PlayfieldGround ground;
    ground.cellsAcross = 230;
    ground.cellsDown = 100;
    ground.cellSize = 1;
    ground.gridWidth = 231;
    ground.gridHeight = 101;
    for (int z = 0; z <= 100; ++z) {
        for (int x = 0; x <= 230; ++x)
            ground.heights.push_back(std::clamp(129.0f - float(x), 9.0f, 29.0f)
                                     + std::abs(float(z) - 50) / 8);
    }
    std::vector<WaterTriangle> surface;
    const std::vector<LiquidCorner> corners = buildLiquidShape(Lava, Still, &ground);
    for (std::size_t i = 0; i + 2 < corners.size(); i += 3)
        surface.push_back({Still, {corners[i].place, corners[i + 1].place, corners[i + 2].place}});
    for (const float z : {47.3f, 50.1f, 52.6f}) {
        float last = 30.1f;
        for (float x = 90; x <= 135; x += 0.13f) {
            const auto height = stillLevelAt(surface, x, z);
            REQUIRE(height);
            CHECK(*height > groundHeightAt(ground, x, z));
            CHECK(last - *height < 1.0f); // no step either
            last = *height;
        }
    }
}

TEST_CASE("A fall that goes on below its pool ends where it meets the water")
{
    PlayfieldGround ground; // far below all of it
    ground.cellsAcross = 1;
    ground.cellsDown = 1;
    ground.cellSize = 300;
    ground.gridWidth = 2;
    ground.gridHeight = 2;
    ground.heights = {-90, -90, -90, -90};
    std::vector<WaterTriangle> water(Lava.begin(), Lava.begin() + 4);
    water.push_back({Still, {{{90, 20, 0}, {220, 20, 0}, {220, 20, 100}}}});
    water.push_back({Still, {{{90, 20, 0}, {220, 20, 100}, {90, 20, 100}}}});
    const auto feet = findFallFeet(water, Still, &ground);
    REQUIRE(feet.size() == 1);
    CHECK(feet[0].height == Approx(10));
    CHECK(feet[0].level == Approx(20));
    CHECK(feet[0].from[0] == Approx(110).margin(2)); // halfway down
}

TEST_CASE("Each kind of liquid has a shape of its own")
{
    CHECK(buildLiquidShape(Lava, StillLiquid::Plain).empty());
    CHECK(findFallFeet(Lava, StillLiquid::Plain).empty());
}

TEST_CASE("Water of one kind can fall into a pool of another, but not into lava")
{
    std::vector<WaterTriangle> water = Lava;
    water[2].type = water[3].type = StillLiquid::BlueGreen + 1;
    CHECK(findFallFeet(water, Still).empty());
    water[4].type = water[5].type = StillLiquid::Plain;
    CHECK(findFallFeet(water, StillLiquid::Plain).size() == 1);
}

TEST_CASE("Still water on a slope falls, but the sea's tilted panels don't")
{
    const auto drop = [](std::uint32_t type, float metres) {
        return WaterTriangle{type, {{{0, 10, 0}, {0, 10, 10}, {10, 10 - metres, 0}}}};
    };
    const std::vector<WaterTriangle> water{
            drop(StillLiquid::Plain, 10), drop(StillLiquid::Plain, 0.5f),
            drop(StillLiquid::Plain + 1, 10), drop(StillLiquid::Swamp, 10), drop(Still, 10)};
    const std::vector<WaterTriangle> marked = markSteepWater(water);
    REQUIRE(marked.size() == water.size());
    CHECK(marked[0].type == StillLiquid::Plain + 1);
    CHECK(marked[1].type == StillLiquid::Plain);
    CHECK(marked[2].type == StillLiquid::Plain + 1);
    CHECK(marked[3].type == StillLiquid::Swamp + 1);
    CHECK(marked[4].type == Still);
}

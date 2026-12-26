// SPDX-License-Identifier: GPL-3.0-only
#include "water_layout.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>

using namespace neweden;
using Catch::Approx;

namespace {

constexpr float Cell = 2;
constexpr int Columns = 80;
constexpr int Rows = 40;

PlayfieldGround groundOf(const std::function<float(int, int)> &height)
{
    PlayfieldGround ground;
    ground.cellsAcross = Columns - 1;
    ground.cellsDown = Rows - 1;
    ground.cellSize = Cell;
    ground.gridWidth = Columns;
    ground.gridHeight = Rows;
    for (int row = 0; row < Rows; ++row) {
        for (int column = 0; column < Columns; ++column)
            ground.heights.push_back(height(column, row));
    }
    return ground;
}

// A plane of two triangles over the points from (column, row) to (lastColumn, lastRow), which
// slopes from one level to another across the columns.
void addPlane(std::vector<WaterTriangle> &water, int column, int row, int lastColumn, int lastRow,
              float level, float lastLevel)
{
    const float x0 = float(column) * Cell, z0 = float(row) * Cell;
    const float x1 = float(lastColumn) * Cell, z1 = float(lastRow) * Cell;
    water.push_back({StillLiquid::Plain, {{{x0, level, z0}, {x1, lastLevel, z0}, {x1, lastLevel, z1}}}});
    water.push_back({StillLiquid::Plain, {{{x0, level, z0}, {x1, lastLevel, z1}, {x0, level, z1}}}});
}

bool isInside(const std::vector<std::array<float, 2>> &outline, float x, float z)
{
    bool inside = false;
    for (std::size_t i = 0, j = outline.size() - 1; i < outline.size(); j = i++) {
        const auto &a = outline[i], &b = outline[j];
        if ((a[1] > z) != (b[1] > z) && x < (b[0] - a[0]) * (z - a[1]) / (b[1] - a[1]) + a[0])
            inside = !inside;
    }
    return inside;
}

float widthAt(const LaidRiver &river, float x, float z)
{
    float nearest = 1e9f, width = 0;
    for (std::size_t i = 0; i + 1 < river.points.size(); ++i) {
        const LaidRiver::Point &a = river.points[i], &b = river.points[i + 1];
        for (int n = 0; n <= 20; ++n) {
            const float share = float(n) / 20;
            const float distance = std::hypot(std::lerp(a.place[0], b.place[0], share) - x,
                                              std::lerp(a.place[2], b.place[2], share) - z);
            if (distance < nearest) {
                nearest = distance;
                width = std::lerp(a.width, b.width, share);
            }
        }
    }
    return width / 2 - nearest;
}

// What has to be true whatever the ground: all the water is in a lake or a river, no lake reaches
// over low ground that isn't its own, and no river's curve runs up.
void check(const WaterLayout &layout, const std::vector<WaterBody> &bodies,
           const PlayfieldGround &ground)
{
    std::vector<char> isWater(ground.heights.size());
    for (const WaterBody &body : bodies) {
        for (const std::uint32_t point : body.points) {
            isWater[point] = 1;
            const float x = float(point % ground.gridWidth) * Cell;
            const float z = float(point / ground.gridWidth) * Cell;
            const bool isInLake = std::ranges::any_of(layout.lakes, [&](const LaidLake &lake) {
                return isInside(lake.outline, x, z);
            });
            const bool isInRiver = std::ranges::any_of(layout.rivers, [&](const LaidRiver &river) {
                return widthAt(river, x, z) >= -3 * Cell; // it doesn't follow a square corner
            });
            INFO("x " << x << ", z " << z);
            CHECK((isInLake || isInRiver));
        }
    }
    for (const LaidLake &lake : layout.lakes) {
        REQUIRE(lake.outline.size() >= 3);
        for (std::size_t point = 0; point < ground.heights.size(); ++point) {
            const float x = float(point % ground.gridWidth) * Cell;
            const float z = float(point / ground.gridWidth) * Cell;
            if (!isWater[point] && ground.heights[point] < lake.level) {
                INFO("x " << x << ", z " << z);
                CHECK_FALSE(isInside(lake.outline, x, z));
            }
        }
    }
    for (const LaidRiver &river : layout.rivers) {
        REQUIRE(river.points.size() >= 2);
        CHECK(river.flow > 0);
        for (std::size_t i = 0; i + 1 < river.points.size(); ++i) {
            const LaidRiver::Point &a = river.points[i], &b = river.points[i + 1];
            CHECK(a.width > 0);
            float before = a.place[1];
            for (int n = 1; n <= 20; ++n) {
                const float t = float(n) / 20, s = 1 - t;
                const float level = s * s * s * a.place[1] + 3 * s * s * t * (a.place[1] + a.after[1])
                                    + 3 * s * t * t * (b.place[1] + b.before[1])
                                    + t * t * t * b.place[1];
                CHECK(level <= before + 1e-3f);
                before = level;
            }
        }
    }
}

// A lake at 30 up to column 25, a channel out of it to column 49, a cliff, and a pool at 10.
PlayfieldGround lakeGround()
{
    return groundOf([](int column, int row) {
        if (column <= 25)
            return row >= 4 && row <= 35 && column >= 2 ? 25.0f : 40.0f;
        if (column <= 49)
            return row >= 18 && row <= 21 ? 27.0f : 40.0f;
        return row >= 10 && row <= 29 && column <= 76 ? 5.0f : 40.0f;
    });
}

std::vector<WaterTriangle> lakeWater()
{
    std::vector<WaterTriangle> water;
    // Planes that share corners are one body of water.
    addPlane(water, 1, 3, 26, 17, 30, 30);
    addPlane(water, 1, 17, 26, 22, 30, 30);
    addPlane(water, 1, 22, 26, 36, 30, 30);
    addPlane(water, 26, 17, 48, 22, 30, 30);
    addPlane(water, 51, 9, 77, 30, 10, 10);
    return water;
}

FallOfKind fallTo(float level)
{
    FallGuide guide;
    guide.way = {1, 0};
    guide.profile = {{{49 * Cell, 30}, {51 * Cell, level}}};
    guide.widths = {{49 * Cell, 18 * Cell, 21 * Cell}, {51 * Cell, 18 * Cell, 21 * Cell}};
    guide.poolLevel = level;
    return {StillLiquid::Plain, guide};
}

} // namespace

TEST_CASE("A lake, the river out of it and the fall into a pool are laid out", "[water-layout]")
{
    const PlayfieldGround ground = lakeGround();
    const std::vector<WaterBody> bodies = findWaterBodies(lakeWater(), ground);
    const std::vector<FallOfKind> falls{fallTo(10)};
    const WaterLayout layout = layOutWater(bodies, falls, ground, {});
    check(layout, bodies, ground);

    REQUIRE(layout.lakes.size() == 2);
    CHECK(layout.lakes[0].level == Approx(30));
    CHECK(layout.lakes[1].level == Approx(10));
    CHECK_FALSE(layout.lakes[0].standsStill);
    CHECK_FALSE(layout.lakes[1].standsStill);

    REQUIRE(layout.falls.size() == 1);
    const LaidFall &fall = layout.falls[0];
    CHECK(fall.lip[1] == Approx(30));
    CHECK(fall.drop == Approx(20));
    CHECK(fall.reach == Approx(2 * Cell));
    CHECK(fall.width >= 3 * Cell);

    REQUIRE(layout.rivers.size() == 1);
    const LaidRiver &river = layout.rivers[0];
    CHECK_FALSE(river.runsOut);
    CHECK(isInside(layout.lakes[0].outline, river.points.front().place[0],
                   river.points.front().place[2]));
    CHECK(river.points.back().place == fall.lip);
    CHECK(fall.flow == river.flow);
    // A straight, even channel needs few points: a person has to move them.
    CHECK(river.points.size() < 8);
}

TEST_CASE("A small drop is part of the river", "[water-layout]")
{
    const PlayfieldGround ground = lakeGround();
    const std::vector<WaterBody> bodies = findWaterBodies(lakeWater(), ground);
    const std::vector<FallOfKind> falls{fallTo(28)};
    CHECK(layOutWater(bodies, falls, ground, {}).falls.empty());
}

TEST_CASE("Water that nothing runs into or out of stands still", "[water-layout]")
{
    // Round, with an island in it.
    const PlayfieldGround ground = groundOf([](int column, int row) {
        const float away = std::hypot(float(column - 40), float(row - 20));
        return away < 5 ? 14.0f - away : away;
    });
    std::vector<WaterTriangle> water;
    addPlane(water, 20, 1, 60, 38, 12.5f, 12.5f);
    const std::vector<WaterBody> bodies = findWaterBodies(water, ground);
    const WaterLayout layout = layOutWater(bodies, {}, ground, {});
    check(layout, bodies, ground);
    REQUIRE(layout.lakes.size() == 1);
    CHECK(layout.lakes[0].standsStill);
    CHECK(layout.lakes[0].outline.size() < 40);
    CHECK(layout.rivers.empty());
    CHECK(layout.falls.empty());
}

TEST_CASE("A channel is one river, whatever its ground is like", "[water-layout]")
{
    // It runs down from column 2 to 77, over low bumps that don't reach the water.
    const PlayfieldGround ground = groundOf([](int column, int row) {
        const float level = 30 - float(column) * 0.1f;
        const float bump = float((column * 7 + row * 13) % 5) * 0.4f;
        return row >= 14 && row <= 25 && column >= 2 ? level - 3 + bump : 40.0f;
    });
    std::vector<WaterTriangle> water;
    addPlane(water, 1, 12, Columns - 1, 27, 30, 22);
    const std::vector<WaterBody> bodies = findWaterBodies(water, ground);
    const WaterLayout layout = layOutWater(bodies, {}, ground, {});
    check(layout, bodies, ground);
    CHECK(layout.rivers.size() == 1);
}

TEST_CASE("A river's branches carry together what comes to the fork", "[water-layout]")
{
    // It runs down from column 2 to 77, around an island from column 30 to 45.
    const PlayfieldGround ground = groundOf([](int column, int row) {
        const bool isIsland = column >= 30 && column <= 45 && row >= 17 && row <= 22;
        const bool isOpen = column >= 24 && column <= 51 ? row >= 12 && row <= 27
                                                         : row >= 17 && row <= 22;
        return isOpen && !isIsland && column >= 2 ? 27.0f - float(column) * 0.1f : 40.0f;
    });
    std::vector<WaterTriangle> water;
    addPlane(water, 1, 10, Columns - 1, 29, 30, 22);
    const std::vector<WaterBody> bodies = findWaterBodies(water, ground);
    const WaterLayout layout = layOutWater(bodies, {}, ground, {});
    check(layout, bodies, ground);
    REQUIRE(layout.rivers.size() == 4);
    const auto flowAt = [&layout](float x) {
        float sum = 0;
        for (const LaidRiver &river : layout.rivers) {
            if (river.points.front().place[0] < x && river.points.back().place[0] > x)
                sum += river.flow;
        }
        return sum;
    };
    const float before = flowAt(15 * Cell);
    CHECK(before > 0);
    CHECK(flowAt(38 * Cell) == Approx(before));
    CHECK(flowAt(65 * Cell) == Approx(before));
    CHECK(std::ranges::count_if(layout.rivers, &LaidRiver::runsOut) == 1);
}

// SPDX-License-Identifier: GPL-3.0-only
#include "water_bodies.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <functional>

using namespace neweden;
using Catch::Approx;

namespace {

constexpr float Cell = 2;
constexpr std::uint32_t Columns = 60;
constexpr std::uint32_t Rows = 20;

// Ground of Columns by Rows points, Cell metres apart, as height(column, row) has it.
PlayfieldGround groundOf(const std::function<float(int, int)> &height)
{
    PlayfieldGround ground;
    ground.cellsAcross = Columns - 1;
    ground.cellsDown = Rows - 1;
    ground.cellSize = Cell;
    ground.gridWidth = Columns;
    ground.gridHeight = Rows;
    for (std::uint32_t row = 0; row < Rows; ++row) {
        for (std::uint32_t column = 0; column < Columns; ++column)
            ground.heights.push_back(height(int(column), int(row)));
    }
    return ground;
}

// A level plane of two triangles over the points from (column, row) to (lastColumn, lastRow).
void addPlane(std::vector<WaterTriangle> &water, int column, int row, int lastColumn,
              int lastRow, float level)
{
    const float x0 = float(column) * Cell, z0 = float(row) * Cell;
    const float x1 = float(lastColumn) * Cell, z1 = float(lastRow) * Cell;
    water.push_back({StillLiquid::Plain, {{{x0, level, z0}, {x1, level, z0}, {x1, level, z1}}}});
    water.push_back({StillLiquid::Plain, {{{x0, level, z0}, {x1, level, z1}, {x0, level, z1}}}});
}

// A river pool at 30 in a basin from column 0 to 24, a channel down the ground from column 25 to
// 34, and a pool at 10 below it from column 35 on. The planes stop a point short of the basins'
// shores.
PlayfieldGround riverGround()
{
    return groundOf([](int column, int row) {
        const bool inBasin = row >= 5 && row <= 14;
        if (column <= 24)
            return inBasin ? 25.0f : 40.0f;
        if (column <= 34)
            return row >= 9 && row <= 10 ? 28.0f - float(column - 25) * 2.5f : 40.0f;
        return inBasin ? 5.0f : 40.0f;
    });
}

std::vector<WaterTriangle> riverWater()
{
    std::vector<WaterTriangle> water;
    addPlane(water, 1, 6, 23, 13, 30);
    addPlane(water, 36, 6, 58, 13, 10);
    return water;
}

const WaterBody &bodyAt(std::span<const WaterBody> bodies, float level)
{
    return *std::ranges::find_if(bodies, [level](const WaterBody &body) {
        return std::abs(body.level - level) < 0.01f;
    });
}

} // namespace

TEST_CASE("A body's liquid fills the low ground around its planes, at their level")
{
    const PlayfieldGround ground = riverGround();
    const std::vector<WaterBody> bodies = findWaterBodies(riverWater(), ground);
    REQUIRE(bodies.size() == 2);
    const WaterBody &upper = bodyAt(bodies, 30);
    CHECK(upper.level == Approx(30));
    // Every point under its liquid is lower than its level there: a volume of liquid between...
    REQUIRE(upper.levels.size() == upper.points.size());
    for (std::size_t i = 0; i < upper.points.size(); ++i)
        CHECK(ground.heights[upper.points[i]] < upper.levels[i]);
    // ...and the shore a point past the planes is still its liquid.
    const std::uint32_t shore = 10 * Columns + 0;
    CHECK(std::ranges::find(upper.points, shore) != upper.points.end());
}

TEST_CASE("Low ground that goes on past the planes is a spill into the body it runs down to")
{
    const PlayfieldGround ground = riverGround();
    const std::vector<WaterBody> bodies = findWaterBodies(riverWater(), ground);
    const WaterBody &upper = bodyAt(bodies, 30);
    const WaterBody &lower = bodyAt(bodies, 10);
    REQUIRE(upper.spills.size() == 1);
    REQUIRE(upper.spillsInto.size() == 1);
    REQUIRE(upper.spillsInto[0].has_value());
    CHECK(&bodies[*upper.spillsInto[0]] == &lower);
    // It spills where the ground does, in the channel, not along the planes' edges.
    for (const std::uint32_t point : upper.spills[0]) {
        CHECK(point % Columns >= 25);
        CHECK(point / Columns >= 9);
        CHECK(point / Columns <= 10);
    }
    CHECK(lower.spills.empty());

    const std::vector<WaterStretch> stretches = findWaterStretches(bodies);
    REQUIRE(stretches.size() == 1);
    CHECK(stretches[0].bodies.size() == 2);
}

TEST_CASE("A river's level is its planes' height at each place, not their average")
{
    // The river's plane falls from 34 at its head to 28 by the channel. Its bank there is 30.5
    // high: below the plane's average, above the level beside it, so the river stays in.
    const PlayfieldGround ground = groundOf([](int column, int row) {
        const bool inBasin = row >= 5 && row <= 14;
        if (column <= 24)
            return inBasin ? 22.0f : column >= 15 ? 30.5f : 40.0f;
        if (column <= 34)
            return row >= 9 && row <= 10 ? 26.0f - float(column - 25) * 2.2f : 40.0f;
        return inBasin ? 3.0f : 40.0f;
    });
    std::vector<WaterTriangle> water;
    const float x0 = Cell, x1 = 23 * Cell, z0 = 6 * Cell, z1 = 13 * Cell;
    water.push_back({StillLiquid::Plain, {{{x0, 34, z0}, {x1, 28, z0}, {x1, 28, z1}}}});
    water.push_back({StillLiquid::Plain, {{{x0, 34, z0}, {x1, 28, z1}, {x0, 34, z1}}}});
    addPlane(water, 36, 6, 58, 13, 8);
    const std::vector<WaterBody> bodies = findWaterBodies(water, ground);
    const WaterBody &river = bodyAt(bodies, 31);
    REQUIRE(river.spills.size() == 1);
    for (const std::uint32_t point : river.spills[0])
        CHECK(point % Columns >= 25);
    REQUIRE(river.spillsInto[0].has_value());
    CHECK(bodies[*river.spillsInto[0]].level == Approx(8));
    CHECK(river.spillLevels[0] < 29);
}

TEST_CASE("Water that runs straight onto a lower body's water spills into it")
{
    // A short fall: the upper pool's basin ends at column 24, where the lower one's begins.
    const PlayfieldGround ground = groundOf([](int column, int row) {
        const bool inBasin = row >= 5 && row <= 14;
        if (column <= 24)
            return inBasin ? 25.0f : 40.0f;
        return inBasin ? 5.0f : 40.0f;
    });
    std::vector<WaterTriangle> water;
    addPlane(water, 1, 6, 24, 13, 30);
    addPlane(water, 25, 6, 58, 13, 10);
    const std::vector<WaterBody> bodies = findWaterBodies(water, ground);
    const WaterBody &upper = bodyAt(bodies, 30);
    REQUIRE(upper.spills.size() == 1);
    REQUIRE(upper.spillsInto[0].has_value());
    CHECK(bodies[*upper.spillsInto[0]].level == Approx(10));
    CHECK(bodyAt(bodies, 10).spills.empty());
}

TEST_CASE("A fall all along the edge of a lower body's planes is a spill")
{
    // The planes of both reach from wall to wall, so the upper water's only way out is onto them.
    const PlayfieldGround ground = groundOf([](int column, int row) {
        const bool inBasin = row >= 5 && row <= 14;
        if (column <= 24)
            return inBasin ? 25.0f : 40.0f;
        return inBasin ? 5.0f : 40.0f;
    });
    std::vector<WaterTriangle> water;
    addPlane(water, 1, 5, 24, 14, 30);
    addPlane(water, 25, 5, 58, 14, 10);
    const std::vector<WaterBody> bodies = findWaterBodies(water, ground);
    const WaterBody &upper = bodyAt(bodies, 30);
    REQUIRE(upper.spills.size() == 1);
    CHECK(upper.spillLevels[0] == Approx(30));
    REQUIRE(upper.spillsInto[0].has_value());
    CHECK(bodies[*upper.spillsInto[0]].level == Approx(10));
    // None of the lower water is the upper body's.
    for (const std::uint32_t point : upper.points)
        CHECK(point % Columns <= 24);
}

TEST_CASE("A pond between the ground's points has its water too")
{
    // One low point, and a plane beside it that covers no point at all.
    const PlayfieldGround ground = groundOf(
            [](int column, int row) { return column == 10 && row == 10 ? 25.0f : 40.0f; });
    const auto pondAt = [](float level) {
        std::vector<WaterTriangle> water;
        water.push_back({StillLiquid::Plain,
                         {{{20.1f, level, 20.1f}, {20.9f, level, 20.1f}, {20.1f, level, 20.9f}}}});
        return water;
    };
    const std::vector<WaterBody> bodies = findWaterBodies(pondAt(30), ground);
    REQUIRE(bodies.size() == 1);
    CHECK(bodies[0].points == std::vector<std::uint32_t>{10 * Columns + 10});
    CHECK(bodies[0].levels == std::vector<float>{30});
    // One that lies in the ground all over doesn't.
    const std::vector<WaterBody> buried = findWaterBodies(pondAt(20), ground);
    REQUIRE(buried.size() == 1);
    CHECK(buried[0].points.empty());
}

TEST_CASE("The marks where players leave are no water")
{
    const PlayfieldGround ground = riverGround();
    std::vector<WaterTriangle> water;
    addPlane(water, 1, 6, 23, 13, 30);
    for (WaterTriangle &triangle : water)
        triangle.type = StillLiquid::ExitMarker;
    CHECK(findWaterBodies(water, ground).empty());
}

TEST_CASE("A pond whose ground rises all around it spills nowhere")
{
    const PlayfieldGround ground = groundOf([](int column, int row) {
        return column >= 5 && column <= 15 && row >= 5 && row <= 14 ? 25.0f : 40.0f;
    });
    std::vector<WaterTriangle> water;
    addPlane(water, 6, 6, 14, 13, 30);
    const std::vector<WaterBody> bodies = findWaterBodies(water, ground);
    REQUIRE(bodies.size() == 1);
    CHECK(bodies[0].spills.empty());
    CHECK(findWaterStretches(bodies).empty());
}

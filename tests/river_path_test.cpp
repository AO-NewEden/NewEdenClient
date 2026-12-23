// SPDX-License-Identifier: GPL-3.0-only
#include "river_path.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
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

// A river at 30 in a channel from column 0 to 24, a gully down the ground from column 25 to 34,
// and a pool below it from column 35 on, whose ground lies poolDepth under its level.
PlayfieldGround riverGround(float poolLevel)
{
    return groundOf([poolLevel](int column, int row) {
        const bool inBasin = row >= 5 && row <= 14;
        if (column <= 24)
            return inBasin ? 25.0f : 40.0f;
        if (column <= 34)
            return row >= 9 && row <= 10 ? 28.0f - float(column - 25) * 0.3f : 40.0f;
        return inBasin ? poolLevel - 5 : 40.0f;
    });
}

std::vector<WaterTriangle> riverWater(float poolLevel)
{
    std::vector<WaterTriangle> water;
    addPlane(water, 1, 6, 23, 13, 30);
    addPlane(water, 36, 6, 58, 13, poolLevel);
    return water;
}

// A lake at 30 from column 0 to 14, wide, with a narrow channel out of it from column 15 to 24,
// then the gully and the pool as above.
PlayfieldGround lakeGround()
{
    return groundOf([](int column, int row) {
        if (column <= 14)
            return row >= 2 && row <= 17 ? 25.0f : 40.0f;
        if (column <= 24)
            return row >= 8 && row <= 11 ? 25.0f : 40.0f;
        if (column <= 34)
            return row >= 9 && row <= 10 ? 28.0f - float(column - 25) * 0.3f : 40.0f;
        return row >= 5 && row <= 14 ? 5.0f : 40.0f;
    });
}

std::vector<WaterTriangle> lakeWater()
{
    std::vector<WaterTriangle> water;
    addPlane(water, 1, 3, 14, 16, 30);
    addPlane(water, 14, 8, 23, 11, 30);
    addPlane(water, 36, 6, 58, 13, 10);
    return water;
}

// What every waterway has to be, whatever the ground: in its body's water, between its banks,
// evenly spaced, running towards where the water leaves.
void checkPath(const RiverPath &path, const PlayfieldGround &ground, float widest)
{
    REQUIRE(path.points.size() >= 2);
    for (std::size_t i = 0; i < path.points.size(); ++i) {
        const RiverPath::Point &point = path.points[i];
        CHECK(groundHeightAt(ground, point.x, point.z) < point.level);
        CHECK(std::hypot(point.way[0], point.way[1]) == Approx(1).margin(1e-4));
        CHECK(point.left + point.right <= widest);
        // Just past each bank the ground is no longer under the water.
        const float past = Cell / 2;
        CHECK(groundHeightAt(ground, point.x - point.way[1] * (point.left + past),
                             point.z + point.way[0] * (point.left + past))
              >= point.level);
        CHECK(groundHeightAt(ground, point.x + point.way[1] * (point.right + past),
                             point.z - point.way[0] * (point.right + past))
              >= point.level);
        if (i > 0) {
            const RiverPath::Point &before = path.points[i - 1];
            const float apart = std::hypot(point.x - before.x, point.z - before.z);
            CHECK(apart > 0);
            CHECK(apart <= Cell * 1.5f);
            // It goes on the way it runs, not back.
            CHECK((point.x - before.x) * before.way[0] + (point.z - before.z) * before.way[1] > 0);
        }
    }
}

} // namespace

TEST_CASE("A river has one waterway, down its middle to where its water leaves it")
{
    const PlayfieldGround ground = riverGround(10);
    const std::vector<WaterBody> bodies = findWaterBodies(riverWater(10), ground);
    const std::vector<RiverPath> paths = findRiverPaths(bodies, ground);
    REQUIRE(paths.size() == 1);
    const RiverPath &path = paths[0];
    checkPath(path, ground, 40);
    CHECK(bodies[path.body].level == Approx(30));
    // It ends by the gully, at the channel's end, and comes from its other end.
    CHECK(path.points.back().x > 22 * Cell);
    CHECK(path.points.front().x < 4 * Cell);
    // Down the middle: about as far from one bank as from the other.
    for (const RiverPath::Point &point : path.points) {
        if (point.x > 6 * Cell && point.x < 20 * Cell)
            CHECK(std::abs(point.left - point.right) <= Cell * 1.5f);
    }
}

TEST_CASE("A waterway that comes to a large drop ends in a fall, into the body below")
{
    const PlayfieldGround ground = riverGround(10);
    const std::vector<WaterBody> bodies = findWaterBodies(riverWater(10), ground);
    const std::vector<RiverPath> paths = findRiverPaths(bodies, ground);
    REQUIRE(paths.size() == 1);
    CHECK(paths[0].end == RiverPath::End::Drop);
    REQUIRE(paths[0].into.has_value());
    CHECK(bodies[*paths[0].into].level == Approx(10));
    CHECK(paths[0].drop > 15);
    CHECK(paths[0].drop <= 20);
}

TEST_CASE("A waterway that comes to a small drop runs on, and does not end in a fall")
{
    const PlayfieldGround ground = riverGround(27.5f);
    const std::vector<WaterBody> bodies = findWaterBodies(riverWater(27.5f), ground);
    const std::vector<RiverPath> paths = findRiverPaths(bodies, ground);
    REQUIRE(paths.size() == 1);
    CHECK(paths[0].end == RiverPath::End::Level);
    CHECK(paths[0].drop < 3);
}

TEST_CASE("Only the channel is a waterway: the lake it runs out of is not")
{
    const PlayfieldGround ground = lakeGround();
    const std::vector<WaterBody> bodies = findWaterBodies(lakeWater(), ground);
    const float widest = 12;
    const std::vector<RiverPath> paths = findRiverPaths(bodies, ground, widest);
    REQUIRE(paths.size() == 1);
    checkPath(paths[0], ground, widest);
    // All of it lies in the channel, past the lake's end at column 14.
    for (const RiverPath::Point &point : paths[0].points)
        CHECK(point.x > 13 * Cell);
    CHECK(paths[0].points.back().x > 22 * Cell);
}

TEST_CASE("A pond that spills nowhere has no waterway")
{
    const PlayfieldGround ground = groundOf([](int column, int row) {
        return column >= 5 && column <= 15 && row >= 5 && row <= 14 ? 25.0f : 40.0f;
    });
    std::vector<WaterTriangle> water;
    addPlane(water, 6, 6, 14, 13, 30);
    const std::vector<WaterBody> bodies = findWaterBodies(water, ground);
    CHECK(findRiverPaths(bodies, ground).empty());
}

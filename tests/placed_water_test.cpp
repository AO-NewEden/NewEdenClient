// SPDX-License-Identifier: GPL-3.0-only
#include "placed_water.h"
#include "river_grid.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>

using namespace neweden;
using Catch::Approx;

namespace {

constexpr float Cell = 2;
constexpr int Columns = 100;
constexpr int Rows = 40;
constexpr float High = 40; // of the land around the water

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

// A lake's basin up to column 25, a channel out of it up to column 60, which is 9 points wide, a
// cliff there, and a pool's basin below it.
PlayfieldGround lakeGround()
{
    return groundOf([](int column, int row) {
        if (column >= 2 && column <= 25 && row >= 4 && row <= 36)
            return 26.0f;
        if (column > 25 && column <= 60 && row >= 16 && row <= 24)
            return 27.0f;
        if (column > 60 && column <= 90 && row >= 8 && row <= 32)
            return 6.0f;
        return High;
    });
}

std::vector<std::array<float, 2>> box(float column, float row, float lastColumn, float lastRow)
{
    return {{column * Cell, row * Cell},
            {lastColumn * Cell, row * Cell},
            {lastColumn * Cell, lastRow * Cell},
            {column * Cell, lastRow * Cell}};
}

LaidRiver riverOf(std::vector<std::array<float, 3>> places, float width, float flow)
{
    LaidRiver river;
    river.flow = flow;
    for (const std::array<float, 3> &place : places)
        river.points.push_back({place, {}, {}, width});
    return river;
}

// The lake, the river out of it, the fall it ends at, and the pool that lands in.
WaterLayout lakeLayout(float flow)
{
    WaterLayout layout;
    layout.lakes.push_back({StillLiquid::Plain, 30, false, box(1, 3, 26.5f, 37)});
    layout.lakes.push_back({StillLiquid::Plain, 10, true, box(60.5f, 7, 91, 33)});
    layout.rivers.push_back(riverOf({{48, 30, 40}, {120, 30, 40}}, 18, flow));
    layout.falls.push_back({StillLiquid::Plain, {120, 30, 40}, {1, 0}, 18, 20, 4, flow});
    return layout;
}

bool hasWater(const WaterBody &body, int column, int row)
{
    return std::ranges::binary_search(body.points, std::uint32_t(row * Columns + column));
}

// Cubic metres a second that run through the grid's cells at some x, after some seconds.
double flowAt(const PlacedWater &water, const PlayfieldGround &ground, float x, float seconds)
{
    const std::vector<RiverGrid> grids = findRiverGrids(water.network, water.bodies, ground, 2);
    REQUIRE(grids.size() == 1);
    ShallowWater running = startWater(grids[0]);
    running.run(seconds);
    const auto column = std::uint32_t((x - grids[0].x) / grids[0].cellSize);
    double flow = 0;
    for (std::uint32_t row = 0; row < running.rows(); ++row) {
        const ShallowWater::Cell &cell = running.cell(column, row);
        flow += double(cell.depth) * cell.speed[0] * grids[0].cellSize;
    }
    return flow;
}

} // namespace

TEST_CASE("A river and the lake it leaves are one body, up to its fall", "[placed_water]")
{
    const PlayfieldGround ground = lakeGround();
    const PlacedWater water = placeWater(lakeLayout(60), ground);
    REQUIRE(water.bodies.size() == 2);
    const bool isFirst = water.bodies[0].highest > water.bodies[1].highest;
    const WaterBody &upper = water.bodies[isFirst ? 0 : 1], &pool = water.bodies[isFirst ? 1 : 0];
    for (int column = 2; column <= 60; ++column) {
        INFO("column " << column);
        CHECK(hasWater(upper, column, 20));
    }
    CHECK(hasWater(pool, 70, 20));
    for (const std::uint32_t point : upper.points)
        CHECK(point % Columns <= 60);
    for (const WaterBody &body : water.bodies) {
        REQUIRE(body.levels.size() == body.points.size());
        CHECK(std::ranges::is_sorted(body.points));
        for (std::size_t i = 0; i < body.points.size(); ++i)
            CHECK(ground.heights[body.points[i]] < body.levels[i]);
    }

    REQUIRE(water.network.reaches.size() == 1);
    const RiverPath &river = water.network.reaches[0];
    CHECK(river.end == RiverPath::End::Drop);
    CHECK(&water.bodies[river.body] == &upper);
    REQUIRE(river.spill.has_value());
    REQUIRE(*river.spill < upper.spills.size());
    CHECK_FALSE(upper.spills[*river.spill].empty());
    REQUIRE(water.falls.size() == 1);
    CHECK(water.falls[0].flow == 60);
    CHECK(water.falls[0].guide.profile.front()[1] == Approx(30));
    CHECK(water.falls[0].guide.profile.back()[1] == Approx(10));
    CHECK(water.falls[0].guide.poolLevel.has_value());
}

TEST_CASE("A ledge isn't dry for a fall drawn a little before it", "[placed_water]")
{
    const PlayfieldGround ground = lakeGround();
    WaterLayout layout = lakeLayout(60);
    layout.falls[0].lip[0] -= 0.4f;
    const PlacedWater water = placeWater(layout, ground);
    const WaterBody &upper = water.bodies[water.bodies[0].highest > water.bodies[1].highest ? 0 : 1];
    for (int row = 16; row <= 24; ++row)
        CHECK(hasWater(upper, 60, row));
}

TEST_CASE("A placed river's water stays on its side of a bank", "[placed_water]")
{
    // A ditch beside the river that is deeper than it, behind a bank one point wide.
    const PlayfieldGround ground = groundOf([](int, int row) {
        if (row >= 16 && row <= 24)
            return 27.0f;
        return row >= 26 && row <= 30 ? 20.0f : High;
    });
    WaterLayout layout;
    layout.rivers.push_back(riverOf({{40, 30, 40}, {160, 30, 40}}, 26, 30));
    const PlacedWater water = placeWater(layout, ground);
    REQUIRE(water.bodies.size() == 1);
    CHECK(hasWater(water.bodies[0], 50, 24));
    for (const std::uint32_t point : water.bodies[0].points)
        CHECK(point / Columns <= 24);
}

TEST_CASE("Only a lake that doesn't stand still is led to its fall", "[placed_water]")
{
    const PlayfieldGround ground = lakeGround();
    WaterLayout layout;
    layout.lakes.push_back({StillLiquid::Plain, 30, false, box(1, 3, 60.5f, 37)});
    layout.falls.push_back({StillLiquid::Plain, {120, 30, 40}, {1, 0}, 18, 20, 4, 40});
    const PlacedWater drifting = placeWater(layout, ground);
    REQUIRE(drifting.network.reaches.size() == 1);
    CHECK(drifting.network.reaches[0].end == RiverPath::End::Drop);
    CHECK(flowAt(drifting, ground, 100, 60) > 10);

    layout.lakes[0].standsStill = true;
    CHECK(placeWater(layout, ground).network.reaches.empty());
}

TEST_CASE("Twice the stated flow is about twice the water", "[placed_water]")
{
    const PlayfieldGround ground = lakeGround();
    for (const float flow : {20.0f, 40.0f}) {
        const double once = flowAt(placeWater(lakeLayout(flow), ground), ground, 90, 120);
        const double twice = flowAt(placeWater(lakeLayout(2 * flow), ground), ground, 90, 120);
        INFO("stated " << flow << ", runs " << once << " and " << twice);
        CHECK(once == Approx(flow).epsilon(0.25));
        CHECK(twice == Approx(2 * flow).epsilon(0.25));
    }
}

TEST_CASE("A river's water moves with its points", "[placed_water]")
{
    const PlayfieldGround ground = groundOf([](int, int) { return 27.0f; });
    WaterLayout layout;
    layout.rivers.push_back(riverOf({{40, 30, 20}, {160, 30, 20}}, 12, 30));
    const PlacedWater before = placeWater(layout, ground);
    CHECK(hasWater(before.bodies[0], 50, 10));
    CHECK_FALSE(hasWater(before.bodies[0], 50, 28));
    for (LaidRiver::Point &point : layout.rivers[0].points)
        point.place[2] = 56;
    const PlacedWater after = placeWater(layout, ground);
    CHECK_FALSE(hasWater(after.bodies[0], 50, 10));
    CHECK(hasWater(after.bodies[0], 50, 28));
}

TEST_CASE("What asks where water is finds all that is placed", "[placed_water]")
{
    const PlayfieldGround ground = lakeGround();
    const PlacedWater water = placeWater(lakeLayout(60), ground);
    const std::vector<WaterTriangle> triangles = trianglesOf(water, ground);
    const auto isOver = [&](std::uint32_t point) {
        const float x = float(point % Columns) * Cell, z = float(point / Columns) * Cell;
        return std::ranges::any_of(triangles, [&](const WaterTriangle &one) {
            if (one.type & 1u)
                return false;
            bool isLeft = true, isRight = true; // both on an edge
            for (std::size_t i = 0; i < 3; ++i) {
                const auto &a = one.corners[i], &b = one.corners[(i + 1) % 3];
                const float turn = (b[0] - a[0]) * (z - a[2]) - (b[2] - a[2]) * (x - a[0]);
                isLeft = isLeft && turn >= 0;
                isRight = isRight && turn <= 0;
            }
            return isLeft || isRight;
        });
    };
    for (const WaterBody &body : water.bodies) {
        for (const std::uint32_t point : body.points)
            CHECK(isOver(point));
    }
    CHECK_FALSE(isOver(2 * Columns + 50));
    CHECK(std::ranges::count_if(triangles, [](const WaterTriangle &one) { return one.type & 1u; }) == 2);
}

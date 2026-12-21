// SPDX-License-Identifier: GPL-3.0-only
#include "pool_shores.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

using namespace neweden;

namespace {

constexpr std::uint32_t Cells = 60;
constexpr float CellSize = 4;
constexpr float Side = Cells * CellSize;
constexpr float Middle = Side / 2;
constexpr float Level = 10;

// Padded, as in the game's records.
PlayfieldGround makeGround(const std::function<float(float, float)> &height)
{
    PlayfieldGround ground;
    ground.cellsAcross = Cells;
    ground.cellsDown = Cells;
    ground.cellSize = CellSize;
    ground.gridWidth = Cells + 29;
    ground.gridHeight = Cells + 29;
    for (std::uint32_t row = 0; row < ground.gridHeight; ++row) {
        for (std::uint32_t column = 0; column < ground.gridWidth; ++column)
            ground.heights.push_back(height(float(column) * CellSize, float(row) * CellSize));
    }
    return ground;
}

// A round basin, its floor far below Level.
PlayfieldGround makeBasin(float radius)
{
    return makeGround([radius](float x, float z) {
        return std::hypot(x - Middle, z - Middle) < radius ? 0.0f : 2 * Level;
    });
}

// A square pool around the middle, smaller than the basin, so that it stops short of the shore.
std::vector<WaterTriangle> makePool(float half, std::uint32_t type = StillLiquid::Plain)
{
    const float low = Middle - half;
    const float high = Middle + half;
    return {{type, {{{low, Level, low}, {high, Level, low}, {low, Level, high}}}},
            {type, {{{high, Level, low}, {high, Level, high}, {low, Level, high}}}}};
}

int coverings(std::span<const WaterTriangle> water, float x, float z)
{
    return int(std::ranges::count_if(
            water, [x, z](const WaterTriangle &triangle) { return distanceTo(triangle, x, z) == 0; }));
}

} // namespace

TEST_CASE("A pool that stops short of its shore is filled out to it, without overlaps")
{
    const PlayfieldGround ground = makeBasin(45); // within ShoreReach of the pool all round
    std::vector<WaterTriangle> water = makePool(28);
    const std::vector<WaterTriangle> added = fillPoolShores(ground, water, SeaMap());
    REQUIRE_FALSE(added.empty());
    for (const WaterTriangle &triangle : added) {
        CHECK(triangle.type == StillLiquid::Plain);
        for (const auto &corner : triangle.corners)
            CHECK(corner[1] == Level);
    }
    water.insert(water.end(), added.begin(), added.end());
    // Places off every edge of the cells and of the pool. Where a cell is partly higher than the
    // pool, the ground hides the water there; a cell that is higher all over gets none.
    const auto lowestOfCell = [&ground](float x, float z) {
        const auto column = std::uint32_t(x / CellSize);
        const auto row = std::uint32_t(z / CellSize);
        const auto height = [&ground](std::uint32_t c, std::uint32_t r) {
            return ground.heights[std::size_t(r) * ground.gridWidth + c];
        };
        return std::min({height(column, row), height(column + 1, row), height(column, row + 1),
                         height(column + 1, row + 1)});
    };
    for (float z = 0.37f; z < Side; z += 1.13f) {
        for (float x = 0.41f; x < Side; x += 1.13f) {
            if (groundHeightAt(ground, x, z) < Level - 0.5f)
                CHECK(coverings(water, x, z) == 1);
            if (lowestOfCell(x, z) >= Level)
                CHECK(coverings(added, x, z) == 0);
        }
    }
}

TEST_CASE("Filling the shore stops at its reach")
{
    constexpr float Half = 4;
    const PlayfieldGround ground = makeBasin(100);
    const std::vector<WaterTriangle> added = fillPoolShores(ground, makePool(Half), SeaMap());
    REQUIRE_FALSE(added.empty());
    // A cell begins within the reach, and its far corner is a diagonal further.
    const float farthest = Half + ShoreReach + 2 * CellSize;
    for (const WaterTriangle &triangle : added) {
        for (const auto &corner : triangle.corners) {
            CHECK(std::abs(corner[0] - Middle) <= farthest);
            CHECK(std::abs(corner[2] - Middle) <= farthest);
        }
    }
}

TEST_CASE("Lava and the sea keep their own shores")
{
    const PlayfieldGround ground = makeBasin(60);
    CHECK(fillPoolShores(ground, makePool(28, StillLiquid::Lava), SeaMap()).empty());

    SeaMap sea; // the sea everywhere
    sea.width = Cells + 1;
    sea.height = Cells + 1;
    sea.cellSize = CellSize;
    sea.points.resize(std::size_t(sea.width) * sea.height);
    for (SeaMap::Point &point : sea.points)
        point.distance = 5;
    CHECK(fillPoolShores(ground, makePool(28), sea).empty());
}

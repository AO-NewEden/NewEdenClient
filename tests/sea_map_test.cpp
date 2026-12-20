// SPDX-License-Identifier: GPL-3.0-only
#include "sea_map.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>

using namespace neweden;
using Catch::Approx;

namespace {

constexpr std::uint32_t Cells = 100;
constexpr float CellSize = 4;
constexpr float Side = Cells * CellSize;

PlayfieldGround makeGround(const std::function<float(float, float)> &height)
{
    PlayfieldGround ground;
    ground.cellsAcross = Cells;
    ground.cellsDown = Cells;
    ground.cellSize = CellSize;
    ground.gridWidth = Cells + 29; // padded, as in the game's records
    ground.gridHeight = Cells + 29;
    for (std::uint32_t row = 0; row < ground.gridHeight; ++row) {
        for (std::uint32_t column = 0; column < ground.gridWidth; ++column)
            ground.heights.push_back(height(float(column) * CellSize, float(row) * CellSize));
    }
    return ground;
}

std::vector<WaterTriangle> makeWater(float level, std::uint32_t type = 0)
{
    return {{type, {{{0, level, 0}, {Side, level, 0}, {0, level, Side}}}},
            {type, {{{Side, level, 0}, {Side, level, Side}, {0, level, Side}}}}};
}

const SeaMap::Point &at(const SeaMap &map, std::uint32_t column, std::uint32_t row)
{
    return map.points.at(std::size_t(row) * map.width + column);
}

// The land rises evenly towards the east, and meets the sea at x = 250.
float beach(float x, float)
{
    return 10 + (x - 250) * 0.1f;
}

} // namespace

TEST_CASE("The sea knows its depth and the way to the shore")
{
    const SeaMap map = findSea(makeGround(beach), makeWater(10));
    REQUIRE(map.width == Cells + 1);
    REQUIRE(map.height == Cells + 1);

    for (const std::uint32_t column : {0u, 20u, 62u, 63u, 90u}) {
        const SeaMap::Point &point = at(map, column, 50);
        const float x = float(column) * CellSize;
        CHECK(point.distance == Approx(250 - x).margin(0.01));
        CHECK(point.depth == Approx((250 - x) * 0.1f).margin(0.01));
        CHECK(point.level == Approx(10));
        CHECK(point.steepness == Approx(0.1).margin(0.001));
    }
    REQUIRE(map.shores.size() == Cells + 1);
    for (const SeaMap::Shore &shore : map.shores) {
        CHECK(shore.x == Approx(250).margin(0.01));
        CHECK(shore.level == Approx(10));
    }
}

TEST_CASE("The nearest shore of an island is found from every side")
{
    const auto island = [](float x, float z) {
        return 30 - std::hypot(x - Side / 2, z - Side / 2);
    };
    const SeaMap map = findSea(makeGround(island), makeWater(10));
    REQUIRE_FALSE(map.points.empty());
    for (std::uint32_t row = 0; row < map.height; row += 10) {
        for (std::uint32_t column = 0; column < map.width; column += 10) {
            const float fromMiddle = std::hypot(float(column) * CellSize - Side / 2,
                                                float(row) * CellSize - Side / 2);
            CHECK(at(map, column, row).distance == Approx(fromMiddle - 20).margin(1));
        }
    }
}

TEST_CASE("Lakes and ponds are not the sea")
{
    SECTION("a lake that doesn't reach the edge")
    {
        const auto lake = [](float x, float z) {
            return std::hypot(x - Side / 2, z - Side / 2) < 150 ? 0.0f : 20.0f;
        };
        CHECK(findSea(makeGround(lake), makeWater(10)).points.empty());
    }
    SECTION("a river that does")
    {
        const auto river = [](float x, float) { return std::abs(x - 200) < 30 ? 0.0f : 20.0f; };
        CHECK(findSea(makeGround(river), makeWater(10)).points.empty());
    }
    SECTION("a pond behind the beach")
    {
        const auto pond = [](float x, float z) {
            return std::hypot(x - 340, z - 200) < 20 ? 5.0f : beach(x, z);
        };
        const SeaMap map = findSea(makeGround(pond), makeWater(10));
        REQUIRE_FALSE(map.points.empty());
        CHECK(at(map, 85, 50).distance == SeaMap::NoSea);
        CHECK(at(map, 70, 50).distance == Approx(-30).margin(0.01)); // the sea's shore
    }
    SECTION("other liquids")
    {
        CHECK(findSea(makeGround(beach), makeWater(10, 2)).points.empty());
    }
    SECTION("a dry playfield")
    {
        CHECK(findSea(makeGround(beach), {}).points.empty());
        CHECK(findSea(makeGround(beach), makeWater(-100)).points.empty());
    }
}

TEST_CASE("The sea continues to the edge, without steps between its panels")
{
    const auto panel = [](float top, float bottom, float level) {
        return std::vector<WaterTriangle>{
                {0, {{{20, level, top}, {Side, level, top}, {20, level, bottom}}}},
                {0, {{{Side, level, top}, {Side, level, bottom}, {20, level, bottom}}}}};
    };
    std::vector<WaterTriangle> water = panel(20, 200, 10);
    const std::vector<WaterTriangle> lower = panel(200, Side - 20, 6);
    water.insert(water.end(), lower.begin(), lower.end());

    const SeaMap map = findSea(makeGround([](float x, float) { return x < 300 ? 0.f : 50.f; }), water);
    REQUIRE_FALSE(map.points.empty());
    CHECK(at(map, 0, 0).level == Approx(10));
    CHECK(at(map, 0, 0).distance > 0);
    CHECK(at(map, 0, Cells).level == Approx(6));
    for (std::uint32_t row = 0; row < Cells; ++row)
        CHECK(std::abs(at(map, 30, row + 1).level - at(map, 30, row).level) < 0.5f);
}

TEST_CASE("A sea without any land has no shore")
{
    const SeaMap map = findSea(makeGround([](float, float) { return 0.0f; }), makeWater(10));
    REQUIRE_FALSE(map.points.empty());
    CHECK(map.shores.empty());
    CHECK(std::ranges::all_of(map.points, [](const SeaMap::Point &point) {
        return std::isfinite(point.distance) && point.distance > Side && point.depth == 10;
    }));
}

TEST_CASE("Water far outside the playfield is harmless")
{
    const float far = 1e30f;
    const std::vector<WaterTriangle> water{
            {0, {{{-far, 10, -far}, {far, 10, -far}, {0, 10, far}}}},
            {0, {{{-900, 10, -900}, {-800, 10, -900}, {-900, 10, -800}}}}};
    const SeaMap map = findSea(makeGround(beach), water);
    CHECK(std::ranges::all_of(map.points, [](const SeaMap::Point &point) {
        return std::isfinite(point.level) && std::isfinite(point.distance);
    }));
}

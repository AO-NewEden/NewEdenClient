// SPDX-License-Identifier: GPL-3.0-only
#include "sea_map.h"

#include "model.h"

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

// A closed box, from low to high.
Model makeBox(std::array<float, 3> low, std::array<float, 3> high)
{
    Model model;
    model.materials.emplace_back();
    Model::Part &part = model.parts.emplace_back();
    for (int corner = 0; corner < 8; ++corner) {
        Model::Vertex vertex;
        for (std::size_t axis = 0; axis < 3; ++axis)
            vertex.position[axis] = (corner >> axis) & 1 ? high[axis] : low[axis];
        part.vertices.push_back(vertex);
    }
    // Two triangles for each side; which way they face doesn't matter here.
    part.corners = {0, 1, 3, 0, 3, 2, 4, 5, 7, 4, 7, 6, 0, 1, 5, 0, 5, 4,
                    2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 3, 7, 1, 7, 5};
    return model;
}

PlacedModel place(const Model &model, float x, float z, float turn = 0)
{
    PlacedObject object;
    object.position = {x, 0, z};
    object.rotation = {0, std::sin(turn / 2), 0, std::cos(turn / 2)};
    return {&model, placementOf(object)};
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

TEST_CASE("A static standing in the sea is a steep shore, with no sea inside it")
{
    const auto flat = [](float, float) { return 0.0f; };
    const Model hull = makeBox({-20, -2, -12}, {20, 15, 12}); // like a ship lying in the water
    for (const float turn : {0.0f, 0.5f, 1.2f}) {
        const std::vector<PlacedModel> statics{place(hull, 200, 200, turn)};
        const SeaMap map = findSea(makeGround(flat), makeWater(10), statics);
        REQUIRE_FALSE(map.shores.empty());
        for (const SeaMap::Shore &shore : map.shores) {
            CHECK(std::hypot(shore.x - 200, shore.z - 200) < 30);
            CHECK(shore.steepness >= 1.1f); // a wall that waves hit
        }
        // Its middle is cut off from the open sea, which reaches up to it from every side.
        CHECK(at(map, 50, 50).distance <= 0);
        for (const auto [column, row] : {std::pair(50u, 40u), std::pair(50u, 60u),
                                         std::pair(40u, 50u), std::pair(60u, 50u)})
            CHECK(at(map, column, row).distance > 0);
        // The depth is always down to the real ground, which the wet sand is drawn on.
        for (const SeaMap::Point &point : map.points) {
            if (point.distance != SeaMap::NoSea)
                CHECK(point.depth == Approx(10));
        }
        // Its shore is nearer than its middle.
        CHECK(at(map, 50, 30).distance > 0);
        CHECK(at(map, 50, 30).distance < std::hypot(200.0f - 50 * CellSize, 200.0f - 30 * CellSize));
    }
}

TEST_CASE("Every static that cuts the water counts, however thin, and no other")
{
    const auto flat = [](float, float) { return 0.0f; };
    const Model pylon = makeBox({-0.3f, -1, -0.3f}, {0.3f, 14, 0.3f});
    const Model above = makeBox({-10, 11, -10}, {10, 20, 10}); // a deck over the water
    const Model below = makeBox({-10, 1, -10}, {10, 8, 10}); // a wreck under it

    const SeaMap thin = findSea(makeGround(flat), makeWater(10), std::vector{place(pylon, 201, 199)});
    CHECK_FALSE(thin.shores.empty());

    const SeaMap open = findSea(makeGround(flat), makeWater(10),
                                std::vector{place(above, 200, 200), place(below, 100, 100)});
    CHECK(open.shores.empty());
}

TEST_CASE("Waves can't rise through a static above the water")
{
    const auto flat = [](float, float) { return 0.0f; };
    const Model deck = makeBox({-10, 11, -10}, {10, 12, 10}); // its underside 1 m above the sea
    const Model wreck = makeBox({-10, 1, -10}, {10, 8, 10}); // all under water
    const Model cloud = makeBox({-10, 30, -10}, {10, 40, 10}); // far above any wave
    const SeaMap map = findSea(makeGround(flat), makeWater(10),
                               std::vector{place(deck, 200, 200), place(wreck, 100, 100),
                                           place(cloud, 300, 300)});
    REQUIRE(map.room.size() == std::size_t(map.roomWidth) * map.roomHeight);
    const auto roomAt = [&](float x, float z) {
        return map.room.at(std::size_t(z / SeaMap::RoomCell) * map.roomWidth
                           + std::size_t(x / SeaMap::RoomCell));
    };
    CHECK(roomAt(200, 200) == Approx(1));
    CHECK(roomAt(195, 207) == Approx(1));
    CHECK(roomAt(215, 200) == SeaMap::MostRise);
    CHECK(roomAt(100, 100) == SeaMap::MostRise);
    CHECK(roomAt(300, 300) == SeaMap::MostRise);
    CHECK(std::ranges::all_of(map.room, [](float room) {
        return room >= 0 && room <= SeaMap::MostRise;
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

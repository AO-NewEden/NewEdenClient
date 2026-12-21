// SPDX-License-Identifier: GPL-3.0-only
#include "liquid_flow.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace neweden;

namespace {

constexpr std::uint32_t Cells = 60;
constexpr float CellSize = 4;
constexpr float Side = Cells * CellSize;
constexpr float Level = 10;

// A trough that runs from west to east, 80 metres wide, full of lava between x = 20 and x = 220.
PlayfieldGround makeGround()
{
    PlayfieldGround ground;
    ground.cellsAcross = Cells;
    ground.cellsDown = Cells;
    ground.cellSize = CellSize;
    ground.gridWidth = Cells + 1;
    ground.gridHeight = Cells + 1;
    for (std::uint32_t row = 0; row <= Cells; ++row) {
        for (std::uint32_t column = 0; column <= Cells; ++column) {
            const float x = float(column) * CellSize;
            const float z = float(row) * CellSize;
            const bool inside = std::abs(z - Side / 2) <= 40 && x >= 20 && x <= 220;
            ground.heights.push_back(inside ? 0.0f : 20.0f);
        }
    }
    return ground;
}

const std::vector<WaterTriangle> Pool{
        {StillLiquid::Lava, {{{0, Level, 0}, {Side, Level, 0}, {0, Level, Side}}}},
        {StillLiquid::Lava, {{{Side, Level, 0}, {Side, Level, Side}, {0, Level, Side}}}}};

// A fall into the pool at its west end, and one out of it at its east end.
const WaterTriangle Into{StillLiquid::Lava + 1, {{{0, 40, 120}, {18, Level, 110}, {18, Level, 130}}}};
const WaterTriangle OutOf{StillLiquid::Lava + 1,
                          {{{222, Level, 110}, {222, Level, 130}, {238, -30, 120}}}};

std::vector<WaterTriangle> poolWith(std::initializer_list<WaterTriangle> falls)
{
    std::vector<WaterTriangle> water = Pool;
    water.insert(water.end(), falls);
    return water;
}

std::array<float, 2> speedAt(const LiquidFlow &flow, float x, float z)
{
    const auto column = std::size_t(x / CellSize);
    const auto row = std::size_t(z / CellSize);
    return flow.speeds.at(row * flow.width + column);
}

} // namespace

TEST_CASE("Lava runs away from a fall into its pool, and towards a fall out of it")
{
    const PlayfieldGround ground = makeGround();
    for (const auto &water : {poolWith({Into}), poolWith({OutOf}), poolWith({Into, OutOf})}) {
        const LiquidFlow flow = findLavaFlow(ground, water);
        REQUIRE(flow.speeds.size() == std::size_t(flow.width) * flow.height);
        for (const float x : {60.0f, 120.0f, 180.0f})
            CHECK(speedAt(flow, x, 120)[0] > 0.05f);
        for (const auto &[x, z] : flow.speeds)
            CHECK(std::hypot(x, z) <= LiquidFlow::FastestLava * 1.001f);
    }
}

TEST_CASE("Lava spreads out from a fall, and stays between its banks")
{
    const LiquidFlow flow = findLavaFlow(makeGround(), poolWith({Into}));
    CHECK(speedAt(flow, 32, 100)[1] < 0); // from the middle towards both sides
    CHECK(speedAt(flow, 32, 140)[1] > 0);
    // Along the banks it hardly runs into them, and on land nothing moves.
    CHECK(std::abs(speedAt(flow, 120, 160)[1]) < speedAt(flow, 120, 160)[0] * 0.3f);
    CHECK(speedAt(flow, 120, 200) == std::array<float, 2>{0, 0});
}

TEST_CASE("Falls into both ends of a pool meet in its middle")
{
    const WaterTriangle other{StillLiquid::Lava + 1,
                              {{{Side, 40, 120}, {222, Level, 110}, {222, Level, 130}}}};
    const LiquidFlow flow = findLavaFlow(makeGround(), poolWith({Into, other}));
    CHECK(speedAt(flow, 60, 120)[0] > 0);
    CHECK(speedAt(flow, 180, 120)[0] < 0);
}

TEST_CASE("Lava on a slope runs downhill, even with a fall into its lower end")
{
    // Level at both ends, and 30 metres lower in the east.
    const auto strip = [](float west, float high, float east, float low) {
        return std::array<WaterTriangle, 2>{
                {{StillLiquid::Lava, {{{west, high, 0}, {east, low, 0}, {west, high, Side}}}},
                 {StillLiquid::Lava, {{{east, low, 0}, {east, low, Side}, {west, high, Side}}}}}};
    };
    std::vector<WaterTriangle> water;
    for (const auto &part : {strip(0, 40, 80, 40), strip(80, 40, 160, Level),
                             strip(160, Level, Side, Level)})
        water.insert(water.end(), part.begin(), part.end());
    PlayfieldGround ground = makeGround();
    for (float &height : ground.heights)
        height = height > 0 ? 60.0f : height;

    const WaterTriangle other{StillLiquid::Lava + 1,
                              {{{Side, 40, 120}, {222, Level, 110}, {222, Level, 130}}}};
    for (const bool withFall : {false, true}) {
        if (withFall)
            water.push_back(other);
        const LiquidFlow flow = findLavaFlow(ground, water);
        REQUIRE_FALSE(flow.speeds.empty());
        for (const float x : {60.0f, 80.0f, 100.0f, 120.0f, 140.0f, 160.0f})
            CHECK(speedAt(flow, x, 120)[0] > 0.05f);
    }
}

TEST_CASE("Without a fall that touches it, a pool lies still")
{
    CHECK(findLavaFlow(makeGround(), Pool).speeds.empty());
    const WaterTriangle far{StillLiquid::Lava + 1, {{{0, 90, 0}, {8, 60, 0}, {0, 60, 8}}}};
    CHECK(findLavaFlow(makeGround(), poolWith({far})).speeds.empty());
}

namespace {

// A river 16 metres wide that runs from x = 20 to x = 140, and then into a lake 160 metres wide, or
// on to the eastern edge of the map.
PlayfieldGround makeRiver(bool withLake)
{
    PlayfieldGround ground = makeGround();
    for (std::uint32_t row = 0; row <= Cells; ++row) {
        for (std::uint32_t column = 0; column <= Cells; ++column) {
            const float x = float(column) * CellSize;
            const float aside = std::abs(float(row) * CellSize - Side / 2);
            const bool lake = withLake && x > 140 && x < 230 && aside < 80;
            const bool river = x >= 20 && aside <= 8 && (!withLake || x < 230);
            ground.heights[std::size_t(row) * ground.gridWidth + column] = lake || river ? 0 : 20;
        }
    }
    return ground;
}

std::vector<WaterTriangle> riverWater(float fallFoot)
{
    std::vector<WaterTriangle> water = Pool;
    for (WaterTriangle &triangle : water)
        triangle.type = StillLiquid::Plain;
    water.push_back({StillLiquid::Plain + 1,
                     {{{0, 40, 120}, {18, fallFoot, 116}, {18, fallFoot, 124}}}});
    return water;
}

} // namespace

TEST_CASE("A river runs from its fall all the way into its lake, which lies nearly still")
{
    // The game's falls often end above the pool.
    for (const float foot : {Level, Level + 4}) {
        const LiquidFlow flow = findRiverFlow(makeRiver(true), riverWater(foot), SeaMap());
        REQUIRE_FALSE(flow.speeds.empty());
        for (const float x : {40.0f, 80.0f, 120.0f})
            CHECK(speedAt(flow, x, 120)[0] > 0.7f);
        CHECK(std::abs(speedAt(flow, 200, 60)[0]) < 0.3f);
    }
}

TEST_CASE("A river runs away from a fall that comes down in steps")
{
    std::vector<WaterTriangle> water = riverWater(Level);
    water.pop_back();
    // Its lower step begins just above the river.
    const auto step = [&](float west, float high, float east, float low) {
        water.push_back({StillLiquid::Plain + 1, {{{west, high, 114}, {east, low, 114},
                                                   {west, high, 126}}}});
        water.push_back({StillLiquid::Plain + 1, {{{east, low, 114}, {east, low, 126},
                                                   {west, high, 126}}}});
    };
    step(2, 40, 12, Level + 4);
    step(12, Level + 4, 22, Level);
    const LiquidFlow flow = findRiverFlow(makeRiver(true), water, SeaMap());
    REQUIRE_FALSE(flow.speeds.empty());
    for (const float x : {40.0f, 80.0f, 120.0f})
        CHECK(speedAt(flow, x, 120)[0] > 0.7f);
}

TEST_CASE("A river without a lake runs off the edge of the map, or into the sea")
{
    const PlayfieldGround ground = makeRiver(false);
    const LiquidFlow toEdge = findRiverFlow(ground, riverWater(Level), SeaMap());
    SeaMap sea;
    sea.width = sea.height = Cells + 1;
    sea.cellSize = CellSize;
    sea.points.resize(std::size_t(sea.width) * sea.height);
    for (std::size_t i = 0; i < sea.points.size(); ++i)
        sea.points[i].distance = i % sea.width > 50 ? 10.0f : -10.0f;
    const LiquidFlow toSea = findRiverFlow(ground, riverWater(Level), sea);
    for (const LiquidFlow *flow : {&toEdge, &toSea}) {
        for (const float x : {40.0f, 120.0f, 180.0f})
            CHECK(speedAt(*flow, x, 120)[0] > 0.7f);
    }
    CHECK(speedAt(toEdge, 230, 120)[0] > 0.7f);
    CHECK(speedAt(toSea, 220, 120) == std::array<float, 2>{0, 0}); // the sea has waves instead
}

TEST_CASE("A river runs to a pipe under a road, and on behind it")
{
    // The road crosses the river between x = 112 and x = 128.
    PlayfieldGround ground = makeRiver(false);
    for (std::uint32_t row = 0; row <= Cells; ++row) {
        for (std::uint32_t column = 28; column <= 32; ++column)
            ground.heights[std::size_t(row) * ground.gridWidth + column] = 20;
    }
    const std::vector<WaterTriangle> water = riverWater(Level);
    const LiquidFlow apart = findRiverFlow(ground, water, SeaMap());
    CHECK(speedAt(apart, 180, 120) == std::array<float, 2>{0, 0});

    const RiverEnd pipe[]{{104, 120, false}, {136, 120, true}};
    const LiquidFlow joined = findRiverFlow(ground, water, SeaMap(), pipe);
    for (const float x : {40.0f, 80.0f, 180.0f, 220.0f})
        CHECK(speedAt(joined, x, 120)[0] > 0.7f);

    // The other way around, it runs against the fall's direction to leave in the west.
    const RiverEnd back[]{{136, 120, false}, {Side, 120, true}};
    CHECK(speedAt(findRiverFlow(ground, water, SeaMap(), back), 180, 120)[0] < -0.7f);
}

TEST_CASE("Lava and water don't make each other flow")
{
    CHECK(findRiverFlow(makeGround(), poolWith({Into}), SeaMap()).speeds.empty());
    CHECK(findLavaFlow(makeGround(), riverWater(Level)).speeds.empty());
}

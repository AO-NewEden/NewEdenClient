// SPDX-License-Identifier: GPL-3.0-only
#include "river_path.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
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

// The ground of a gully from column 25 to 34 in the given rows, or of the land beside it.
float gullyGround(int column, bool inGully)
{
    return inGully ? 28.0f - float(column - 25) * 0.3f : 40.0f;
}

// A river at 30 in a channel from column 0 to 24, a gully down the ground from column 25 to 34,
// and a pool below it from column 35 on, whose ground lies 5 under its level.
PlayfieldGround riverGround(float poolLevel)
{
    return groundOf([poolLevel](int column, int row) {
        const bool inBasin = row >= 5 && row <= 14;
        if (column <= 24)
            return inBasin ? 25.0f : 40.0f;
        if (column <= 34)
            return gullyGround(column, row >= 9 && row <= 10);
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
            return gullyGround(column, row >= 9 && row <= 10);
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

// What every network has to be, whatever the ground: each reach in its body's water, between its
// banks, evenly spaced, running on from one node to another.
void checkNetwork(const RiverNetwork &network, const PlayfieldGround &ground, float widest)
{
    for (const RiverPath &reach : network.reaches) {
        REQUIRE(reach.points.size() >= 2);
        REQUIRE(reach.from < network.nodes.size());
        REQUIRE(reach.to < network.nodes.size());
        CHECK(reach.from != reach.to);
        // It begins and ends at its nodes.
        CHECK(std::hypot(reach.points.front().x - network.nodes[reach.from].x,
                         reach.points.front().z - network.nodes[reach.from].z)
              < 1e-3f);
        CHECK(std::hypot(reach.points.back().x - network.nodes[reach.to].x,
                         reach.points.back().z - network.nodes[reach.to].z)
              < 1e-3f);
        CHECK((reach.end == RiverPath::End::Junction) == !reach.spill.has_value());
        for (std::size_t i = 0; i < reach.points.size(); ++i) {
            const RiverPath::Point &point = reach.points[i];
            CHECK(groundHeightAt(ground, point.x, point.z) < point.level);
            CHECK(std::hypot(point.way[0], point.way[1]) == Approx(1).margin(1e-4));
            // Just past each bank the ground is no longer under the water, unless the water goes
            // on farther than a bank is looked for: four times as far as a river may be wide.
            const float past = Cell / 8;
            if (point.left < 4 * widest)
                CHECK(groundHeightAt(ground, point.x - point.way[1] * (point.left + past),
                                     point.z + point.way[0] * (point.left + past))
                      >= point.level);
            if (point.right < 4 * widest)
                CHECK(groundHeightAt(ground, point.x + point.way[1] * (point.right + past),
                                     point.z - point.way[0] * (point.right + past))
                      >= point.level);
            if (i > 0) {
                const RiverPath::Point &before = reach.points[i - 1];
                const float apart = std::hypot(point.x - before.x, point.z - before.z);
                CHECK(apart > 0);
                CHECK(apart <= Cell * 1.5f);
                // It goes on the way it runs, not back.
                CHECK((point.x - before.x) * before.way[0] + (point.z - before.z) * before.way[1]
                      > 0);
            }
        }
    }
}

std::size_t beginningAt(const RiverNetwork &network, std::size_t node)
{
    return std::size_t(std::ranges::count_if(network.reaches, [node](const RiverPath &reach) {
        return reach.from == node;
    }));
}

std::size_t endingAt(const RiverNetwork &network, std::size_t node)
{
    return std::size_t(std::ranges::count_if(network.reaches, [node](const RiverPath &reach) {
        return reach.to == node;
    }));
}

} // namespace

TEST_CASE("A river has one reach, down its middle to where its water leaves it")
{
    const PlayfieldGround ground = riverGround(10);
    const std::vector<WaterBody> bodies = findWaterBodies(riverWater(10), ground);
    const RiverNetwork network = findRiverNetwork(bodies, ground);
    checkNetwork(network, ground, 40);
    REQUIRE(network.reaches.size() == 1);
    const RiverPath &reach = network.reaches[0];
    CHECK(bodies[reach.body].level == Approx(30));
    // It ends by the gully, at the channel's end, and comes from its other end.
    CHECK(reach.points.back().x > 22 * Cell);
    CHECK(reach.points.front().x < 4 * Cell);
    // Down the middle: about as far from one bank as from the other.
    for (const RiverPath::Point &point : reach.points) {
        CHECK(point.left + point.right <= 40);
        if (point.x > 6 * Cell && point.x < 20 * Cell)
            CHECK(std::abs(point.left - point.right) <= Cell * 1.5f);
    }
}

TEST_CASE("A reach that comes to a large drop ends in a fall, into the body below")
{
    const PlayfieldGround ground = riverGround(10);
    const std::vector<WaterBody> bodies = findWaterBodies(riverWater(10), ground);
    const RiverNetwork network = findRiverNetwork(bodies, ground);
    REQUIRE(network.reaches.size() == 1);
    const RiverPath &reach = network.reaches[0];
    CHECK(reach.end == RiverPath::End::Drop);
    REQUIRE(reach.into.has_value());
    CHECK(bodies[*reach.into].level == Approx(10));
    CHECK(reach.drop > 15);
    CHECK(reach.drop <= 20);
}

TEST_CASE("A reach that comes to a small drop runs on, and does not end in a fall")
{
    const PlayfieldGround ground = riverGround(27.5f);
    const std::vector<WaterBody> bodies = findWaterBodies(riverWater(27.5f), ground);
    const RiverNetwork network = findRiverNetwork(bodies, ground);
    REQUIRE(network.reaches.size() == 1);
    CHECK(network.reaches[0].end == RiverPath::End::Level);
    CHECK(network.reaches[0].drop < 3);
}

TEST_CASE("Only the channel is a waterway: the lake it runs out of is not")
{
    const PlayfieldGround ground = lakeGround();
    const std::vector<WaterBody> bodies = findWaterBodies(lakeWater(), ground);
    const float widest = 12;
    const RiverNetwork network = findRiverNetwork(bodies, ground, widest);
    checkNetwork(network, ground, widest);
    REQUIRE(network.reaches.size() == 1);
    // All of it lies in the channel: past the lake's end at column 14, in rows 8 to 11.
    for (const RiverPath::Point &point : network.reaches[0].points) {
        CHECK(point.x > 13 * Cell);
        CHECK(point.z > 7 * Cell);
        CHECK(point.z < 12 * Cell);
    }
    CHECK(network.reaches[0].points.back().x > 22 * Cell);
}

TEST_CASE("Water wider than a river is a waterway where its level falls, and lake where it's level")
{
    const PlayfieldGround ground = riverGround(10);
    const float widest = 12; // the basin is wider
    // Level at 30, above water that is hardly lower: all lake.
    {
        const PlayfieldGround level = riverGround(27.5f);
        const std::vector<WaterBody> bodies = findWaterBodies(riverWater(27.5f), level);
        CHECK(findRiverNetwork(bodies, level, widest).reaches.empty());
    }
    // The same water with its plane falling from 31 at column 1 to 30 at column 23: it runs.
    std::vector<WaterTriangle> water;
    const float x0 = 1 * Cell, x1 = 23 * Cell, z0 = 6 * Cell, z1 = 13 * Cell;
    water.push_back({StillLiquid::Plain, {{{x0, 31, z0}, {x1, 30, z0}, {x1, 30, z1}}}});
    water.push_back({StillLiquid::Plain, {{{x0, 31, z0}, {x1, 30, z1}, {x0, 31, z1}}}});
    addPlane(water, 36, 6, 58, 13, 10);
    const std::vector<WaterBody> bodies = findWaterBodies(water, ground);
    const RiverNetwork network = findRiverNetwork(bodies, ground, widest);
    checkNetwork(network, ground, widest);
    REQUIRE(network.reaches.size() == 1);
    const RiverPath &reach = network.reaches[0];
    CHECK(reach.end == RiverPath::End::Drop);
    CHECK(reach.points.front().level > reach.points.back().level + 0.5f);
    for (const RiverPath::Point &point : reach.points) {
        if (point.x < 23 * Cell) // in the basin, before the gully
            CHECK(point.left + point.right > widest);
    }
}

TEST_CASE("A lake that is wide right up to a fall is a waterway just before it")
{
    const PlayfieldGround ground = riverGround(10);
    const float widest = 12; // the basin is wider
    const std::vector<WaterBody> bodies = findWaterBodies(riverWater(10), ground);
    const RiverNetwork network = findRiverNetwork(bodies, ground, widest);
    REQUIRE(network.reaches.size() == 1);
    const RiverPath &reach = network.reaches[0];
    CHECK(reach.end == RiverPath::End::Drop);
    REQUIRE(reach.points.size() >= 2);
    for (const RiverPath::Point &point : reach.points) {
        CHECK(point.x > 15 * Cell); // the rest is lake
        CHECK(point.way[0] > 0);
        // As wide as the gully that it falls into, not as the lake.
        CHECK(point.left + point.right <= widest);
    }
}

TEST_CASE("A lake with islands has no waterways in it, however narrow the water between them")
{
    // The lake and its channel are one body, under one plane. In the lake stand two islands: one
    // in its middle, and one close to its shore, with a narrow strip of water behind it.
    const PlayfieldGround ground = groundOf([](int column, int row) {
        const bool isIsland = column >= 5 && column <= 8
                && ((row >= 9 && row <= 10) || (row >= 4 && row <= 5));
        if (column <= 14)
            return row >= 2 && row <= 17 && !isIsland ? 25.0f : 40.0f;
        if (column <= 24)
            return row >= 8 && row <= 11 ? 25.0f : 40.0f;
        if (column <= 34)
            return gullyGround(column, row >= 9 && row <= 10);
        return row >= 5 && row <= 14 ? 5.0f : 40.0f;
    });
    std::vector<WaterTriangle> water;
    addPlane(water, 1, 3, 23, 16, 30);
    addPlane(water, 36, 6, 58, 13, 10);
    const std::vector<WaterBody> bodies = findWaterBodies(water, ground);
    const float widest = 12;
    const RiverNetwork network = findRiverNetwork(bodies, ground, widest);
    checkNetwork(network, ground, widest);
    REQUIRE(!network.reaches.empty());
    for (const RiverPath &reach : network.reaches) {
        for (const RiverPath::Point &point : reach.points)
            CHECK(point.x > 13 * Cell);
    }
    // Every reach leads to where the water leaves, and every node is one that a reach uses.
    CHECK(std::ranges::count_if(network.reaches, [](const RiverPath &reach) {
        return reach.end == RiverPath::End::Drop;
    }) == 1);
    for (std::size_t n = 0; n < network.nodes.size(); ++n)
        CHECK(beginningAt(network, n) + endingAt(network, n) > 0);
}

TEST_CASE("A river that leaves over two falls forks: one reach to the fork, one to each fall")
{
    // Two gullies out of the channel, in rows 6 to 7 and 12 to 13.
    const PlayfieldGround ground = groundOf([](int column, int row) {
        const bool inBasin = row >= 5 && row <= 14;
        if (column <= 24)
            return inBasin ? 25.0f : 40.0f;
        if (column <= 34)
            return gullyGround(column, (row >= 6 && row <= 7) || (row >= 12 && row <= 13));
        return inBasin ? 5.0f : 40.0f;
    });
    const std::vector<WaterBody> bodies = findWaterBodies(riverWater(10), ground);
    const RiverNetwork network = findRiverNetwork(bodies, ground);
    checkNetwork(network, ground, 40);
    std::vector<const RiverPath *> falls;
    for (const RiverPath &reach : network.reaches) {
        if (reach.end == RiverPath::End::Drop)
            falls.push_back(&reach);
    }
    REQUIRE(falls.size() == 2);
    CHECK(falls[0]->spill != falls[1]->spill);
    // Both come from the same fork, which one reach runs to.
    CHECK(falls[0]->from == falls[1]->from);
    CHECK(beginningAt(network, falls[0]->from) == 2);
    CHECK(endingAt(network, falls[0]->from) == 1);
    CHECK(network.reaches.size() == 3);
}

TEST_CASE("Around an island a river splits and comes together again")
{
    // An island in the middle of the channel, from column 8 to 15 in rows 9 and 10.
    const PlayfieldGround ground = groundOf([](int column, int row) {
        const bool inBasin = row >= 5 && row <= 14;
        if (column <= 24) {
            if (column >= 8 && column <= 15 && row >= 9 && row <= 10)
                return 40.0f;
            return inBasin ? 25.0f : 40.0f;
        }
        if (column <= 34)
            return gullyGround(column, row >= 9 && row <= 10);
        return inBasin ? 5.0f : 40.0f;
    });
    const std::vector<WaterBody> bodies = findWaterBodies(riverWater(10), ground);
    const RiverNetwork network = findRiverNetwork(bodies, ground);
    checkNetwork(network, ground, 40);
    // Two reaches run from the same node to the same node, one on each side of the island.
    const RiverPath *one = nullptr, *other = nullptr;
    for (const RiverPath &a : network.reaches) {
        for (const RiverPath &b : network.reaches) {
            if (&a < &b && a.from == b.from && a.to == b.to) {
                one = &a;
                other = &b;
            }
        }
    }
    REQUIRE(one);
    const auto sideOf = [](const RiverPath &reach) {
        const RiverPath::Point &middle = reach.points[reach.points.size() / 2];
        return middle.z < 9.5f * Cell;
    };
    CHECK(sideOf(*one) != sideOf(*other));
    // And the river runs on as one from where they meet, to its fall.
    CHECK(beginningAt(network, one->to) == 1);
    CHECK(std::ranges::count_if(network.reaches, [](const RiverPath &reach) {
        return reach.end == RiverPath::End::Drop;
    }) == 1);
}

TEST_CASE("Two falls into the same water below: their water comes together there")
{
    // The upper river leaves over two gullies into one lower river, which runs on from column 35
    // to 49 and leaves by a gully of its own into a pool at the map's end.
    const PlayfieldGround ground = groundOf([](int column, int row) {
        const bool inBasin = row >= 5 && row <= 14;
        if (column <= 24)
            return inBasin ? 25.0f : 40.0f;
        if (column <= 34)
            return gullyGround(column, (row >= 6 && row <= 7) || (row >= 12 && row <= 13));
        if (column <= 49)
            return inBasin ? 5.0f : 40.0f;
        if (column <= 54)
            return row >= 9 && row <= 10 ? 8.0f - float(column - 50) * 0.3f : 40.0f;
        return inBasin ? -15.0f : 40.0f;
    });
    std::vector<WaterTriangle> water;
    addPlane(water, 1, 6, 23, 13, 30);
    addPlane(water, 36, 6, 48, 13, 10);
    addPlane(water, 56, 6, 58, 13, -10);
    const std::vector<WaterBody> bodies = findWaterBodies(water, ground);
    const RiverNetwork network = findRiverNetwork(bodies, ground);
    checkNetwork(network, ground, 40);
    // In the lower river two reaches, one from under each fall, end at one node, and one runs on.
    bool isJoined = false;
    for (std::size_t node = 0; node < network.nodes.size(); ++node) {
        const bool inLower = std::ranges::any_of(network.reaches, [&](const RiverPath &reach) {
            return reach.to == node && bodies[reach.body].level == Approx(10);
        });
        isJoined = isJoined
                || (inLower && endingAt(network, node) == 2 && beginningAt(network, node) == 1);
    }
    CHECK(isJoined);
}

TEST_CASE("Level water beside lower ground stands still if it's connected to no other water")
{
    // The river's channel and the gully beside its end, with no pool below.
    const PlayfieldGround ground = riverGround(10);
    std::vector<WaterTriangle> water;
    addPlane(water, 1, 6, 23, 13, 30);
    std::vector<WaterBody> bodies = findWaterBodies(water, ground);
    REQUIRE(bodies.size() == 1);
    REQUIRE(!bodies[0].spills.empty());
    REQUIRE(!bodies[0].spillsInto[0].has_value());
    CHECK(findRiverNetwork(bodies, ground).reaches.empty());

    // The same water runs if its planes fall towards the gully.
    const float x0 = 1 * Cell, x1 = 23 * Cell, z0 = 6 * Cell, z1 = 13 * Cell;
    water = {{StillLiquid::Plain, {{{x0, 31, z0}, {x1, 30, z0}, {x1, 30, z1}}}},
             {StillLiquid::Plain, {{{x0, 31, z0}, {x1, 30, z1}, {x0, 31, z1}}}}};
    bodies = findWaterBodies(water, ground);
    CHECK(findRiverNetwork(bodies, ground).reaches.size() == 1);
}

TEST_CASE("A pond that spills nowhere has no waterway")
{
    const PlayfieldGround ground = groundOf([](int column, int row) {
        return column >= 5 && column <= 15 && row >= 5 && row <= 14 ? 25.0f : 40.0f;
    });
    std::vector<WaterTriangle> water;
    addPlane(water, 6, 6, 14, 13, 30);
    const std::vector<WaterBody> bodies = findWaterBodies(water, ground);
    const RiverNetwork network = findRiverNetwork(bodies, ground);
    CHECK(network.reaches.empty());
    CHECK(network.nodes.empty());
}

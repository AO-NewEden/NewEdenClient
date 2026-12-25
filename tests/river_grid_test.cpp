// SPDX-License-Identifier: GPL-3.0-only
#include "river_grid.h"

#include "fall_lip.h"
#include "model.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <optional>

using namespace neweden;
using Catch::Approx;

namespace {

constexpr float Cell = 2;
constexpr std::uint32_t Columns = 60;
constexpr std::uint32_t Rows = 20;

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

void addPlane(std::vector<WaterTriangle> &water, int column, int row, int lastColumn,
              int lastRow, float level)
{
    const float x0 = float(column) * Cell, z0 = float(row) * Cell;
    const float x1 = float(lastColumn) * Cell, z1 = float(lastRow) * Cell;
    water.push_back({StillLiquid::Plain, {{{x0, level, z0}, {x1, level, z0}, {x1, level, z1}}}});
    water.push_back({StillLiquid::Plain, {{{x0, level, z0}, {x1, level, z1}, {x0, level, z1}}}});
}

// A lake at 30 from column 0 to 14, wide, with a narrow channel out of it from column 15 to 24,
// a gully down the ground from column 25 to 34, and a pool below it from column 35 on.
PlayfieldGround lakeGround(float poolLevel)
{
    return groundOf([poolLevel](int column, int row) {
        if (column <= 14)
            return row >= 2 && row <= 17 ? 25.0f : 40.0f;
        if (column <= 24)
            return row >= 8 && row <= 11 ? 25.0f : 40.0f;
        if (column <= 34)
            return row >= 9 && row <= 10 ? 28.0f - float(column - 25) * 0.3f : 40.0f;
        return row >= 5 && row <= 14 ? poolLevel - 5 : 40.0f;
    });
}

// The lake and its channel under one plane, which makes them one body, or under a plane each,
// which makes them two.
std::vector<WaterTriangle> lakeWater(float poolLevel, bool onePlane)
{
    std::vector<WaterTriangle> water;
    if (onePlane) {
        addPlane(water, 1, 3, 23, 16, 30);
    } else {
        addPlane(water, 1, 3, 14, 16, 30);
        addPlane(water, 14, 8, 23, 11, 30);
    }
    addPlane(water, 36, 6, 58, 13, poolLevel);
    return water;
}

constexpr float Widest = 12;

struct Scene
{
    PlayfieldGround ground;
    std::vector<WaterBody> bodies;
    RiverNetwork network;
    std::vector<RiverGrid> grids;
};

Scene sceneOf(float poolLevel, float cellSize = 1, bool onePlane = true)
{
    Scene scene;
    scene.ground = lakeGround(poolLevel);
    scene.bodies = findWaterBodies(lakeWater(poolLevel, onePlane), scene.ground);
    scene.network = findRiverNetwork(scene.bodies, scene.ground, Widest);
    scene.grids = findRiverGrids(scene.network, scene.bodies, scene.ground, cellSize);
    return scene;
}

// The grid's cell over a place; nothing if the place is outside the grid.
std::optional<std::size_t> cellAt(const RiverGrid &grid, float x, float z)
{
    const float column = std::floor((x - grid.x) / grid.cellSize);
    const float row = std::floor((z - grid.z) / grid.cellSize);
    if (column < 0 || row < 0 || column >= float(grid.columns) || row >= float(grid.rows))
        return std::nullopt;
    return grid.index(std::uint32_t(column), std::uint32_t(row));
}

// The middle of a ground point's own cells of the grid, a quarter of a cell off the point so that
// it's on no edge between two of them.
std::array<float, 2> placeOf(const PlayfieldGround &ground, std::uint32_t point, float cellSize)
{
    return {float(point % ground.gridWidth) * ground.cellSize + 0.25f * cellSize,
            float(point / ground.gridWidth) * ground.cellSize + 0.25f * cellSize};
}

// A closed box, its sides facing out. Without its underside it's open below.
Model makeBox(const std::array<float, 3> &low, const std::array<float, 3> &high,
              bool hasUnderside = true)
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
    part.corners = {2, 6, 7, 2, 7, 3, 0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5,
                    0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6};
    if (hasUnderside)
        part.corners.insert(part.corners.end(), {0, 1, 5, 0, 5, 4});
    return model;
}

PlacedModel place(const Model &model, float x, float height, float z)
{
    PlacedObject object;
    object.position = {x, height, z};
    return {&model, placementOf(object)};
}

// The middle of the scene's channel, whose bed is at 25 and water at 30.
constexpr float ChannelX = 19.5f * Cell;
constexpr float ChannelZ = 9.5f * Cell;

std::vector<RiverGrid> gridsWith(const Scene &scene, const std::vector<PlacedModel> &statics)
{
    return findRiverGrids(scene.network, scene.bodies, scene.ground, 1, statics);
}

} // namespace

TEST_CASE("A river's grid holds its waterways from bank to bank, with the ground in each cell")
{
    const Scene scene = sceneOf(10);
    REQUIRE(scene.grids.size() == 1);
    const RiverGrid &grid = scene.grids[0];
    REQUIRE(grid.ground.size() == std::size_t(grid.columns) * grid.rows);
    REQUIRE(grid.levels.size() == grid.ground.size());
    REQUIRE(grid.held.size() == grid.ground.size());
    for (const RiverPath &reach : scene.network.reaches) {
        CHECK(reach.body == grid.body);
        for (const RiverPath::Point &point : reach.points) {
            CHECK(cellAt(grid, point.x - point.way[1] * point.left, point.z + point.way[0] * point.left));
            CHECK(cellAt(grid, point.x + point.way[1] * point.right,
                         point.z - point.way[0] * point.right));
        }
    }
    for (std::uint32_t row = 0; row < grid.rows; ++row) {
        for (std::uint32_t column = 0; column < grid.columns; ++column) {
            const float x = grid.x + (float(column) + 0.5f) * grid.cellSize;
            const float z = grid.z + (float(row) + 0.5f) * grid.cellSize;
            CHECK(grid.ground[grid.index(column, row)] == groundHeightAt(scene.ground, x, z));
        }
    }
}

TEST_CASE("A river's grid starts with the channel full to the planes' level, and running free")
{
    const Scene scene = sceneOf(10);
    REQUIRE(scene.grids.size() == 1);
    const RiverGrid &grid = scene.grids[0];
    REQUIRE(scene.network.reaches.size() == 1);
    const std::vector<RiverPath::Point> &points = scene.network.reaches[0].points;
    REQUIRE(points.size() > 4);
    // Along its middle, away from its two ends.
    for (std::size_t i = 2; i + 2 < points.size(); ++i) {
        const auto cell = cellAt(grid, points[i].x, points[i].z);
        REQUIRE(cell);
        CHECK(grid.levels[*cell] == Approx(points[i].level));
        CHECK(std::isnan(grid.held[*cell]));
    }
    // No cell starts with water below its ground.
    for (std::size_t cell = 0; cell < grid.ground.size(); ++cell) {
        if (!std::isnan(grid.levels[cell]))
            CHECK(grid.levels[cell] > grid.ground[cell]);
    }
}

TEST_CASE("A lake in a river's grid runs free, and is refilled to its plane's level")
{
    const Scene scene = sceneOf(10);
    REQUIRE(scene.grids.size() == 1);
    const RiverGrid &grid = scene.grids[0];
    const WaterBody &body = scene.bodies[grid.body];
    std::size_t kept = 0;
    for (std::size_t i = 0; i < body.points.size(); ++i) {
        const auto place = placeOf(scene.ground, body.points[i], grid.cellSize);
        if (place[0] > 13.5f * Cell) // the lake ends at column 14, where the channel begins
            continue;
        const auto cell = cellAt(grid, place[0], place[1]);
        if (!cell)
            continue;
        CHECK(std::isnan(grid.held[*cell]));
        CHECK(grid.refilled[*cell] == Approx(body.levels[i]));
        CHECK(grid.levels[*cell] == Approx(body.levels[i]));
        CHECK(!grid.runs[*cell]); // it's kept from standing too high as well
        ++kept;
    }
    CHECK(kept > 0);
}

TEST_CASE("None of a body's own water is held still in its river's grid")
{
    for (const float poolLevel : {10.0f, 28.5f}) {
        const Scene scene = sceneOf(poolLevel);
        REQUIRE(!scene.grids.empty());
        for (const RiverGrid &grid : scene.grids) {
            const WaterBody &body = scene.bodies[grid.body];
            for (const std::uint32_t point : body.points) {
                const auto place = placeOf(scene.ground, point, grid.cellSize);
                if (const auto cell = cellAt(grid, place[0], place[1]))
                    CHECK(std::isnan(grid.held[*cell]));
            }
        }
    }
}

TEST_CASE("A river's bay runs free too")
{
    // Beside the channel, behind a wall, with its mouth at column 17.
    const auto isBay = [](int column, int row) {
        return (column == 17 && row == 12) || (column >= 17 && column <= 21 && (row == 13 || row == 14));
    };
    PlayfieldGround ground = lakeGround(10);
    for (int row = 0; row < int(Rows); ++row) {
        for (int column = 0; column < int(Columns); ++column) {
            if (isBay(column, row))
                ground.heights[std::size_t(row) * Columns + std::size_t(column)] = 25;
        }
    }
    const std::vector<WaterBody> bodies = findWaterBodies(lakeWater(10, true), ground);
    const auto grids = findRiverGrids(findRiverNetwork(bodies, ground, 20), bodies, ground, 1);
    REQUIRE(grids.size() == 1);
    for (int column = 19; column <= 21; ++column) {
        const auto cell = cellAt(grids[0], float(column) * Cell + 0.25f, 13.5f * Cell + 0.25f);
        REQUIRE(cell);
        CHECK(grids[0].levels[*cell] == Approx(30));
        CHECK(std::isnan(grids[0].held[*cell]));
    }
}

TEST_CASE("What shows of a river's water fades to nothing where its grid cuts the lake")
{
    RiverGrid grid;
    grid.cellSize = 1;
    CHECK(shownAt(grid, 5, 5) == 1); // nothing is cut
    grid.cuts = {{0.5f, 0.5f}, {0.5f, 1.5f}};
    CHECK(shownAt(grid, 0, 1) == 0);
    CHECK(shownAt(grid, 500, 1) == 1);
    float before = 0;
    for (float x = 0; x < 100; x += 1) {
        const float shown = shownAt(grid, x, 1);
        CHECK(shown >= before);
        CHECK(shown - before < 0.1f); // no line anywhere
        before = shown;
    }
}

TEST_CASE("A river that spills nowhere has a grid too, and runs down its planes")
{
    // One long basin whose plane falls from column 1 to column 57.
    const PlayfieldGround ground = groundOf([](int column, int row) {
        return row >= 7 && row <= 12 && column >= 1 && column <= 57 ? 25 - float(column) * 0.02f : 40.0f;
    });
    const float x0 = 1 * Cell, x1 = 57 * Cell, z0 = 7 * Cell, z1 = 12 * Cell;
    std::vector<WaterTriangle> water;
    water.push_back({StillLiquid::Plain, {{{x0, 28, z0}, {x1, 27, z0}, {x1, 27, z1}}}});
    water.push_back({StillLiquid::Plain, {{{x0, 28, z0}, {x1, 27, z1}, {x0, 28, z1}}}});
    const std::vector<WaterBody> bodies = findWaterBodies(water, ground);
    const RiverNetwork network = findRiverNetwork(bodies, ground);
    const auto grids = findRiverGrids(network, bodies, ground, 1);
    REQUIRE(grids.size() == 1);
    ShallowWater solver = startWater(grids[0]);
    solver.run(30);
    for (const RiverPath &reach : network.reaches) {
        CHECK(!reach.spill);
        const RiverPath::Point &middle = reach.points[reach.points.size() / 2];
        const auto cell = cellAt(grids[0], middle.x, middle.z);
        REQUIRE(cell);
        const auto column = std::uint32_t(*cell % grids[0].columns);
        const auto row = std::uint32_t(*cell / grids[0].columns);
        CHECK(solver.cell(column, row).speed[0] > 0.1f);
        CHECK(solver.levelAt(column, row) == Approx(middle.level).margin(0.3f));
    }
}

TEST_CASE("A river that reaches the playfield's edge runs on out of it there")
{
    // Its planes are lowest in the middle, and hardly rise from there to the edge past column 58.
    const PlayfieldGround ground = groundOf([](int column, int row) {
        return row >= 7 && row <= 12 && column >= 1 ? 24.0f : 40.0f;
    });
    const float x0 = 1 * Cell, x1 = 30 * Cell, x2 = 59 * Cell, z0 = 7 * Cell, z1 = 12 * Cell;
    std::vector<WaterTriangle> water;
    water.push_back({StillLiquid::Plain, {{{x0, 28, z0}, {x1, 27, z0}, {x1, 27, z1}}}});
    water.push_back({StillLiquid::Plain, {{{x0, 28, z0}, {x1, 27, z1}, {x0, 28, z1}}}});
    water.push_back({StillLiquid::Plain, {{{x1, 27, z0}, {x2, 27.1f, z0}, {x2, 27.1f, z1}}}});
    water.push_back({StillLiquid::Plain, {{{x1, 27, z0}, {x2, 27.1f, z1}, {x1, 27, z1}}}});
    const std::vector<WaterBody> bodies = findWaterBodies(water, ground);
    REQUIRE(bodies.size() == 1);
    const RiverNetwork network = findRiverNetwork(bodies, ground);
    REQUIRE(network.reaches.size() == 1);
    const RiverPath &reach = network.reaches[0];
    CHECK(reach.end == RiverPath::End::Edge);
    CHECK(reach.points.front().x < 5 * Cell);
    CHECK(reach.points.back().x == Approx(x2));

    const auto grids = findRiverGrids(network, bodies, ground, 1);
    REQUIRE(grids.size() == 1);
    const RiverGrid &grid = grids[0];
    const auto last = cellAt(grid, x2 - 0.5f, 9.5f * Cell);
    REQUIRE(last);
    CHECK(grid.held[*last] == Approx(27.1f));
    CHECK(grid.levels[*last] == Approx(27.1f)); // it's drawn right up to the edge
    CHECK(grid.cuts.empty()); // and doesn't fade to still water there
    ShallowWater solver = startWater(grid);
    solver.run(60);
    for (const float x : {20 * Cell, 40 * Cell, 55 * Cell}) {
        const auto cell = cellAt(grid, x + 0.5f, 9.5f * Cell);
        REQUIRE(cell);
        const auto column = std::uint32_t(*cell % grid.columns), row = std::uint32_t(*cell / grid.columns);
        CHECK(solver.cell(column, row).speed[0] > 0.1f);
        CHECK(solver.levelAt(column, row) == Approx(grid.refilled[*cell]).margin(0.5f));
    }
}

TEST_CASE("The water of a fall sets the river that it lands in running")
{
    // One long basin whose plane hardly falls, and a fall that lands at its start.
    const PlayfieldGround ground = groundOf([](int column, int row) {
        return row >= 7 && row <= 12 && column >= 1 && column <= 57 ? 25.0f : 40.0f;
    });
    const float x0 = 1 * Cell, x1 = 57 * Cell, z0 = 7 * Cell, z1 = 12 * Cell;
    std::vector<WaterTriangle> water;
    water.push_back({StillLiquid::Plain, {{{x0, 28, z0}, {x1, 27.4f, z0}, {x1, 27.4f, z1}}}});
    water.push_back({StillLiquid::Plain, {{{x0, 28, z0}, {x1, 27.4f, z1}, {x0, 28, z1}}}});
    const std::vector<WaterBody> bodies = findWaterBodies(water, ground);
    const auto grids = findRiverGrids(findRiverNetwork(bodies, ground), bodies, ground, 1);
    REQUIRE(grids.size() == 1);

    FallGuide fall;
    fall.way = {1, 0};
    fall.profile = {{4, 38}, {8, 28}};
    fall.widths = {{4, z0, z1}, {8, z0, z1}};
    RiverGrid poured = grids[0];
    const double discharge = 40;
    REQUIRE(pourFall(poured, fall, discharge));
    double sum = 0;
    for (const float rate : poured.poured)
        sum += double(rate) * poured.cellSize * poured.cellSize;
    CHECK(sum == Approx(discharge));

    ShallowWater still = startWater(grids[0]), running = startWater(poured);
    still.run(30);
    running.run(30);
    const auto cell = cellAt(poured, 30, 9.5f * Cell);
    REQUIRE(cell);
    const auto column = std::uint32_t(*cell % poured.columns), row = std::uint32_t(*cell / poured.columns);
    CHECK(running.cell(column, row).speed[0] > 2 * still.cell(column, row).speed[0]);
    CHECK(running.cell(column, row).speed[0] > 0.3f);

    // One that lands elsewhere leaves the river as it is.
    fall.profile = {{-200, 38}, {-190, 28}};
    RiverGrid other = grids[0];
    CHECK_FALSE(pourFall(other, fall, discharge));
    CHECK(other.poured == grids[0].poured);
}

TEST_CASE("A fall foams in a lake with no way out, and doesn't fill it up")
{
    const Scene scene = sceneOf(10);
    REQUIRE(scene.grids.size() == 1);
    FallGuide fall;
    fall.way = {1, 0};
    fall.profile = {{60, 30}, {74, 10}};
    fall.widths = {{60, 7 * Cell, 12 * Cell}, {74, 7 * Cell, 12 * Cell}};
    auto grids = findRiverGrids(scene.network, scene.bodies, scene.ground, 1, {}, {&fall, 1});
    REQUIRE(grids.size() == 2);
    const auto other = std::ranges::find_if(grids, [&](const RiverGrid &grid) {
        return grid.body != scene.grids[0].body;
    });
    REQUIRE(other != grids.end());
    RiverGrid &pool = *other;
    const float level = scene.bodies[pool.body].level;
    CHECK(level == Approx(10));
    CHECK(pool.isClosed);
    CHECK_FALSE(scene.grids[0].isClosed);
    REQUIRE(pourFall(pool, fall, 5000)); // as much as a deep pond above it seems to hold
    for (std::size_t cell = 0; cell < pool.poured.size(); ++cell) {
        CHECK(pool.striking[cell] >= pool.poured[cell]);
        CHECK(pool.striking[cell] < 1);
    }
    ShallowWater water = startWater(pool);
    water.run(60);
    const auto foot = cellAt(pool, 78, 9.5f * Cell);
    REQUIRE(foot);
    CHECK(water.cell(std::uint32_t(*foot % pool.columns), std::uint32_t(*foot / pool.columns)).foam > 0.05f);
    double sum = 0;
    int count = 0;
    for (std::uint32_t row = 0; row < pool.rows; ++row) {
        for (std::uint32_t column = 0; column < pool.columns; ++column) {
            if (std::isnan(pool.refilled[pool.index(column, row)]))
                continue;
            sum += water.levelAt(column, row);
            ++count;
        }
    }
    REQUIRE(count > 0);
    CHECK(sum / count == Approx(level).margin(0.15));
}

TEST_CASE("A lake that stands higher than the ground beside it isn't emptied by a fall")
{
    // Its plane ends in the middle of a slope that goes on down.
    const PlayfieldGround ground = groundOf([](int column, int) { return 28 - 0.3f * float(column); });
    std::vector<WaterBody> bodies(1);
    bodies[0].level = bodies[0].lowest = bodies[0].highest = 30;
    for (std::uint32_t row = 5; row <= 14; ++row) {
        for (std::uint32_t column = 10; column <= 20; ++column) {
            bodies[0].points.push_back(row * Columns + column);
            bodies[0].levels.push_back(30);
        }
    }
    FallGuide fall;
    fall.way = {1, 0};
    fall.profile = {{18, 45}, {22, 30}};
    fall.widths = {{18, 16, 24}, {22, 16, 24}};
    auto grids = findRiverGrids({}, bodies, ground, 1, {}, {&fall, 1});
    REQUIRE(grids.size() == 1);
    REQUIRE(pourFall(grids[0], fall, 100));
    ShallowWater solver = startWater(grids[0]);
    solver.run(30);
    for (std::uint32_t row = 0; row < grids[0].rows; ++row) {
        for (std::uint32_t column = 0; column < grids[0].columns; ++column) {
            if (std::isnan(grids[0].refilled[grids[0].index(column, row)]))
                CHECK(solver.cell(column, row).depth < 0.01f);
            else
                CHECK(solver.levelAt(column, row) == Approx(30).margin(0.5));
        }
    }
}

TEST_CASE("Of a large lake, only the water around a fall's foot is run")
{
    const PlayfieldGround ground = groundOf([](int column, int row) {
        return row >= 2 && row <= 17 && column >= 1 && column <= 57 ? 25.0f : 40.0f;
    });
    std::vector<WaterTriangle> water;
    addPlane(water, 1, 2, 57, 17, 30);
    const std::vector<WaterBody> bodies = findWaterBodies(water, ground);
    const RiverNetwork network = findRiverNetwork(bodies, ground);
    REQUIRE(network.reaches.empty());
    CHECK(findRiverGrids(network, bodies, ground, 1).empty());
    FallGuide fall;
    fall.way = {1, 0};
    fall.profile = {{0, 45}, {4, 30}};
    fall.widths = {{0, 16, 24}, {4, 16, 24}};
    const auto grids = findRiverGrids(network, bodies, ground, 1, {}, {&fall, 1});
    REQUIRE(grids.size() == 1);
    CHECK(cellAt(grids[0], 40, 20));
    CHECK_FALSE(cellAt(grids[0], 110, 20));
    CHECK(!grids[0].cuts.empty()); // so that it fades into the rest of the lake
}

TEST_CASE("A fall that lands in a river's own grid leaves that as it is")
{
    const PlayfieldGround ground = groundOf([](int column, int row) {
        return row >= 7 && row <= 12 && column >= 1 && column <= 57 ? 25.0f : 40.0f;
    });
    const float x0 = 1 * Cell, x1 = 57 * Cell, z0 = 7 * Cell, z1 = 12 * Cell;
    std::vector<WaterTriangle> water;
    water.push_back({StillLiquid::Plain, {{{x0, 28, z0}, {x1, 27.4f, z0}, {x1, 27.4f, z1}}}});
    water.push_back({StillLiquid::Plain, {{{x0, 28, z0}, {x1, 27.4f, z1}, {x0, 28, z1}}}});
    const std::vector<WaterBody> bodies = findWaterBodies(water, ground);
    const RiverNetwork network = findRiverNetwork(bodies, ground);
    const auto before = findRiverGrids(network, bodies, ground, 1);
    REQUIRE(before.size() == 1);
    FallGuide fall;
    fall.way = {1, 0};
    fall.profile = {{20, 45}, {30, 28}};
    fall.widths = {{20, z0, z1}, {30, z0, z1}};
    const auto after = findRiverGrids(network, bodies, ground, 1, {}, {&fall, 1});
    REQUIRE(after.size() == 1);
    CHECK(after[0].x == before[0].x);
    CHECK(after[0].z == before[0].z);
    CHECK(after[0].columns == before[0].columns);
    CHECK(after[0].rows == before[0].rows);
}

TEST_CASE("Still water comes over a fall's lip as wide and deep as the ground lets it")
{
    const PlayfieldGround ground = lakeGround(10);
    FallGuide fall;
    fall.way = {1, 0};
    fall.profile = {{ChannelX, 30}, {ChannelX + 10, 10}};
    fall.widths = {{ChannelX, ChannelZ - 1, ChannelZ + 1}, {ChannelX + 10, ChannelZ - 1, ChannelZ + 1}};
    const FallGuide wide = widenedLip(fall, ground);
    CHECK(wide.widths.front().left < fall.widths.front().left);
    CHECK(wide.widths.front().right > fall.widths.front().right);
    CHECK(wide.widths.back().left == fall.widths.back().left);
    const std::vector<LipFlow> flow = standingFlow(wide, ground);
    CHECK(dischargeOf(flow) > dischargeOf(standingFlow(fall, ground)));
    CHECK(flow[flow.size() / 2].depth == Approx(5));
}

TEST_CASE("Still water comes over a fall's lip only as deep as over the crest before it")
{
    // A deep pond, a crest two metres under its water, and the lip where the ground is far down.
    const PlayfieldGround ground = groundOf([](int column, int) {
        return column < 10 ? 20.0f : column == 10 ? 28.0f : 0.0f;
    });
    FallGuide fall;
    fall.way = {1, 0};
    fall.profile = {{11 * Cell, 30}, {11 * Cell + 4, 5}};
    fall.widths = {{11 * Cell, 20, 40}, {11 * Cell + 4, 20, 40}};
    const std::vector<LipFlow> flow = standingFlow(fall, ground);
    REQUIRE(!flow.empty());
    for (const LipFlow &strip : flow) {
        CHECK(strip.depth == Approx(2));
        CHECK(strip.level == Approx(30));
    }
}

TEST_CASE("Water falls clear of a cliff, slides down a slope, and stays beside its neighbours")
{
    constexpr float Lip = 20;
    const auto pathsOver = [](const PlayfieldGround &ground, float speed) {
        std::vector<LipFlow> starts;
        for (float across = 14; across <= 24; across += 0.25f)
            starts.push_back({across, 30.2f, 0.2f, speed, 0});
        return fallPaths(ground, {1, 0}, Lip, starts, 5, 100);
    };
    const auto check = [](const PlayfieldGround &ground, const std::vector<FallPath> &paths) {
        for (std::size_t p = 0; p < paths.size(); ++p) {
            REQUIRE(paths[p].points.size() == paths[0].points.size());
            for (std::size_t i = 0; i < paths[p].points.size(); ++i) {
                const auto &[along, height, across] = paths[p].points[i].place;
                if (paths[p].points[i].runs)
                    CHECK(height >= groundHeightAt(ground, along, across) - 0.01f);
                // No row covers metres of the way at once, which would smear what is drawn on it.
                if (i > 0) {
                    const auto &above = paths[p].points[i - 1].place;
                    CHECK(std::hypot(along - above[0], height - above[1]) < 3 * FallPath::Spacing);
                }
                if (p > 0) {
                    const auto &beside = paths[p - 1].points[i].place;
                    CHECK(std::hypot(along - beside[0], height - beside[1]) < 0.5f);
                }
            }
        }
    };
    const PlayfieldGround cliff = groundOf([](int column, int) { return column <= 10 ? 30.0f : 0.0f; });
    const std::vector<FallPath> falling = pathsOver(cliff, 4);
    check(cliff, falling);
    float clearest = 0;
    for (const FallPath::Point &point : falling[20].points)
        clearest = std::max(clearest, point.clear);
    CHECK(clearest > 1.4f);

    // Down two metres for each three along: it never leaves that for long.
    const PlayfieldGround slope = groundOf([](int column, int) {
        return std::max(30 - std::max(float(column - 10), 0.0f) * Cell * 2 / 3, 0.0f);
    });
    const std::vector<FallPath> sliding = pathsOver(slope, 1);
    check(slope, sliding);
    for (const FallPath::Point &point : sliding[20].points)
        CHECK(point.clear < 0.5f);
}

TEST_CASE("Water that falls beside a steep bank goes on into it, and fills a gully from side to side")
{
    // The cliff from column 10 on, with a bank across the fall from row 12 on.
    const PlayfieldGround bank = groundOf([](int column, int row) {
        return row >= 12 ? 40.0f : column <= 10 ? 30.0f : 0.0f;
    });
    // A slope down with its lowest line along the middle.
    const PlayfieldGround gully = groundOf([](int column, int row) {
        return 30 - std::max(float(column - 10), 0.0f) * Cell + std::abs(float(row) - 9) * 0.4f;
    });
    std::vector<LipFlow> starts;
    for (float across = 14; across <= 23.5f; across += 0.25f)
        starts.push_back({across, 32, 1, 2, 0});
    for (const PlayfieldGround &ground : {bank, gully}) {
        const std::vector<FallPath> paths = fallPaths(ground, {1, 0}, 20, starts, 5, 100);
        for (std::size_t p = 0; p < paths.size(); ++p) {
            for (const FallPath::Point &point : paths[p].points) {
                CHECK(point.place[2] == Approx(starts[p].across));
                CHECK(point.place[1] < 33); // none climbs the bank
            }
        }
    }
}

TEST_CASE("Another body's water in a river's grid is kept at its level")
{
    const Scene scene = sceneOf(10, 1, false);
    REQUIRE(scene.grids.size() == 1);
    const RiverGrid &grid = scene.grids[0];
    std::size_t kept = 0;
    for (std::size_t b = 0; b < scene.bodies.size(); ++b) {
        if (b == grid.body)
            continue;
        const WaterBody &body = scene.bodies[b];
        for (std::size_t i = 0; i < body.points.size(); ++i) {
            const auto place = placeOf(scene.ground, body.points[i], grid.cellSize);
            const auto cell = cellAt(grid, place[0], place[1]);
            if (!cell || body.levels[i] <= grid.ground[*cell])
                continue;
            CHECK(grid.held[*cell] == Approx(body.levels[i]));
            CHECK(grid.levels[*cell] == Approx(body.levels[i]));
            ++kept;
        }
    }
    CHECK(kept > 0);
}

TEST_CASE("A river that nothing runs into is kept full at its head")
{
    const Scene scene = sceneOf(10);
    REQUIRE(scene.grids.size() == 1);
    const RiverGrid &grid = scene.grids[0];
    const RiverPath::Point &head = scene.network.reaches[0].points.front();
    const auto cell = cellAt(grid, head.x, head.z);
    REQUIRE(cell);
    CHECK(grid.refilled[*cell] == Approx(head.level));
}

TEST_CASE("Where a river ends at a drop its water leaves the grid: the cells there are outlets")
{
    const Scene scene = sceneOf(10);
    REQUIRE(scene.grids.size() == 1);
    const RiverGrid &grid = scene.grids[0];
    const RiverPath &reach = scene.network.reaches[0];
    REQUIRE(reach.end == RiverPath::End::Drop);
    REQUIRE(reach.spill);
    const WaterBody &body = scene.bodies[grid.body];
    REQUIRE(!body.spills[*reach.spill].empty());
    for (const std::uint32_t point : body.spills[*reach.spill]) {
        const auto place = placeOf(scene.ground, point, grid.cellSize);
        const auto cell = cellAt(grid, place[0], place[1]);
        REQUIRE(cell);
        CHECK(grid.held[*cell] == ShallowWater::Outlet);
        CHECK(std::isnan(grid.levels[*cell]));
    }
}

TEST_CASE("Water that runs over the banks leaves the grid at its edge, and doesn't pile up there")
{
    // The lake's long banks are just over its water, and fall away behind.
    Scene scene = sceneOf(20);
    PlayfieldGround &ground = scene.ground;
    for (std::uint32_t column = 0; column <= 14; ++column) {
        for (const std::uint32_t row : {0u, 1u, Rows - 2, Rows - 1})
            ground.heights[std::size_t(row) * ground.gridWidth + column] =
                    row == 0 || row == Rows - 1 ? 20.0f : 30.2f;
    }
    RiverGrid grid = findRiverGrids(scene.network, scene.bodies, ground, 1).front();
    for (std::size_t cell = 0; cell < grid.poured.size(); ++cell) {
        if (!std::isnan(grid.refilled[cell]))
            grid.poured[cell] = 0.3f;
    }
    ShallowWater water = startWater(grid);
    water.run(10);
    int behind = 0;
    for (const std::uint32_t row : {0u, grid.rows - 1}) {
        for (std::uint32_t column = 0; column < grid.columns; ++column) {
            const std::size_t cell = grid.index(column, row);
            if (!std::isnan(grid.refilled[cell]) || grid.ground[cell] > 30)
                continue;
            ++behind;
            CHECK(water.cell(column, row).depth < 0.01f);
        }
    }
    CHECK(behind > 0);
}

TEST_CASE("Where a river ends on water a little below, the cells there are kept at that level")
{
    const float poolLevel = 28.5f;
    const Scene scene = sceneOf(poolLevel);
    REQUIRE(!scene.grids.empty());
    const RiverGrid &grid = scene.grids[0];
    const RiverPath &reach = scene.network.reaches[0];
    REQUIRE(reach.end == RiverPath::End::Level);
    REQUIRE(reach.spill);
    REQUIRE(reach.into);
    const float below = scene.bodies[*reach.into].level;
    const WaterBody &body = scene.bodies[grid.body];
    for (const std::uint32_t point : body.spills[*reach.spill]) {
        const auto place = placeOf(scene.ground, point, grid.cellSize);
        const auto cell = cellAt(grid, place[0], place[1]);
        REQUIRE(cell);
        CHECK(grid.held[*cell] == std::max(below, grid.ground[*cell]));
    }
}

TEST_CASE("A rock standing on the ground is part of a river's bed")
{
    const Scene scene = sceneOf(10);
    REQUIRE(scene.grids.size() == 1);
    const RiverGrid &bare = scene.grids[0];
    // Out of the water, and all under it; closed, sunk into the bed, and open below.
    for (const float top : {32.0f, 27.0f}) {
        for (const bool hasUnderside : {true, false}) {
            const Model rock = makeBox({-2, -1, -2}, {2, top - 25, 2}, hasUnderside);
            const auto grids = gridsWith(scene, {place(rock, ChannelX, 25, ChannelZ)});
            REQUIRE(grids.size() == 1);
            const RiverGrid &grid = grids[0];
            REQUIRE(grid.ground.size() == bare.ground.size());
            std::size_t raised = 0;
            for (std::uint32_t row = 0; row < grid.rows; ++row) {
                for (std::uint32_t column = 0; column < grid.columns; ++column) {
                    const std::size_t cell = grid.index(column, row);
                    const float x = grid.x + (float(column) + 0.5f) * grid.cellSize;
                    const float z = grid.z + (float(row) + 0.5f) * grid.cellSize;
                    if (std::abs(x - ChannelX) < 2 && std::abs(z - ChannelZ) < 2) {
                        ++raised;
                        CHECK(grid.ground[cell] == Approx(std::max(top, bare.ground[cell])));
                    } else {
                        CHECK(grid.ground[cell] == bare.ground[cell]);
                    }
                    // Water lies on the rock, never in it.
                    if (!std::isnan(grid.levels[cell]))
                        CHECK(grid.levels[cell] > grid.ground[cell]);
                }
            }
            CHECK(raised > 0);
            const auto middle = cellAt(grid, ChannelX, ChannelZ);
            REQUIRE(middle);
            CHECK(std::isnan(grid.levels[*middle]) == (top > 30));
        }
    }
}

TEST_CASE("A rock resting on another is part of a river's bed too")
{
    const Scene scene = sceneOf(10);
    const Model lower = makeBox({-2, -1, -2}, {2, 2, 2});
    const Model upper = makeBox({-2, 1.5f, -2}, {2, 6, 2});
    const auto grids = gridsWith(scene, {place(upper, ChannelX, 25, ChannelZ),
                                         place(lower, ChannelX, 25, ChannelZ)});
    REQUIRE(grids.size() == 1);
    const auto middle = cellAt(grids[0], ChannelX, ChannelZ);
    REQUIRE(middle);
    CHECK(grids[0].ground[*middle] == Approx(31));
}

TEST_CASE("Any static that is solid is part of a river's bed, whatever its material")
{
    const Scene scene = sceneOf(10);
    // Some ruins and walls are drawn like leaves.
    Model ruin = makeBox({-2, -1, -2}, {2, 7, 2});
    const auto check = [&] {
        const auto grids = gridsWith(scene, {place(ruin, ChannelX, 25, ChannelZ)});
        REQUIRE(grids.size() == 1);
        const auto middle = cellAt(grids[0], ChannelX, ChannelZ);
        REQUIRE(middle);
        CHECK(grids[0].ground[*middle] == Approx(32));
    };
    ruin.materials[0].blend = Model::Blend::Alpha;
    check();
    ruin.materials[0].twoSided = true;
    check();
    ruin.materials[0].blend = Model::Blend::None;
    ruin.materials[0].cutoff = 128;
    check();
}

TEST_CASE("A river runs on under a bridge and through leaves")
{
    const Scene scene = sceneOf(10);
    REQUIRE(scene.grids.size() == 1);
    const Model deck = makeBox({-2, 6, -8}, {2, 6.5f, 8});
    // Leaves have no underside.
    Model cutOut = makeBox({-2, -1, -2}, {2, 4, 2}, false);
    cutOut.materials[0].cutoff = 128;
    Model blended = makeBox({-2, -1, -2}, {2, 4, 2}, false);
    blended.materials[0].blend = Model::Blend::Alpha;
    // A bridge whose road has no underside of its own, over the bridge's.
    Model road = makeBox({-2, 7, -8}, {2, 7.5f, 8}, false);
    Model::Part &under = road.parts.emplace_back(deck.parts.front());
    under.material = 0;
    for (const Model *model : std::array<const Model *, 4>{&deck, &road, &cutOut, &blended}) {
        const auto grids = gridsWith(scene, {place(*model, ChannelX, 25, ChannelZ)});
        REQUIRE(grids.size() == 1);
        CHECK(grids[0].ground == scene.grids[0].ground);
    }
}

TEST_CASE("A river foams at a pillar too thin for its cells, and runs on past it")
{
    const Scene scene = sceneOf(10, 2);
    REQUIRE(scene.grids.size() == 1);
    const RiverGrid &bare = scene.grids[0];
    // Where four cells meet, so that it stands over the middle of none.
    const float column = std::round((ChannelX - bare.x) / 2), row = std::round((ChannelZ - bare.z) / 2);
    const float x = bare.x + column * 2, z = bare.z + row * 2;
    const Model pillar = makeBox({-0.7f, -1, -0.7f}, {0.7f, 10, 0.7f});
    const Model deck = makeBox({-6, 20, -6}, {6, 21, 6}); // over the banks too
    const std::vector<PlacedModel> statics{place(pillar, x, 25, z), place(deck, x, 25, z)};
    const auto grids = findRiverGrids(scene.network, scene.bodies, scene.ground, 2, statics);
    REQUIRE(grids.size() == 1);
    CHECK(grids[0].ground == bare.ground);
    float sum = 0;
    for (const float share : grids[0].obstructed)
        sum += share;
    CHECK(sum == Approx(1)); // four square metres of the river's, and none under the deck
    const auto beside = cellAt(grids[0], x + 0.5f, z + 0.5f);
    REQUIRE(beside);
    CHECK(grids[0].obstructed[*beside] == Approx(0.25f));

    ShallowWater with = startWater(grids[0]), without = startWater(bare);
    with.run(30);
    without.run(30);
    const auto c = std::uint32_t(*beside % bare.columns), r = std::uint32_t(*beside / bare.columns);
    REQUIRE(without.cell(c, r).speed[0] > 0.1f);
    CHECK(with.cell(c, r).foam > without.cell(c, r).foam);
    CHECK(with.cell(c, r).speed[0] == Approx(without.cell(c, r).speed[0]));
}

TEST_CASE("A river foams at a pillar that ends just below its surface, and runs on under it")
{
    for (const float cellSize : {1.0f, 2.0f}) {
        INFO("cells of " << cellSize << " m");
        const Scene scene = sceneOf(10, cellSize);
        REQUIRE(scene.grids.size() == 1);
        const RiverGrid &bare = scene.grids[0];
        // The bed is at 25 and the water at 30: one goes into it, the other ends above it.
        const Model dips = makeBox({-2, 4.8f, -2}, {2, 8, 2});
        const Model hangs = makeBox({-2, 5.2f, -2}, {2, 8, 2});
        const auto gridWith = [&](const Model &model) {
            const std::vector<PlacedModel> statics{place(model, ChannelX, 25, ChannelZ)};
            const auto grids = findRiverGrids(scene.network, scene.bodies, scene.ground, cellSize, statics);
            REQUIRE(grids.size() == 1);
            CHECK(grids[0].ground == bare.ground);
            return grids[0];
        };
        const RiverGrid grid = gridWith(dips);
        CHECK(std::ranges::all_of(gridWith(hangs).obstructed, [](float share) { return share == 0; }));
        const auto middle = cellAt(grid, ChannelX, ChannelZ);
        REQUIRE(middle);
        CHECK(grid.obstructed[*middle] > 0.5f);

        ShallowWater with = startWater(grid), without = startWater(bare);
        with.run(30);
        without.run(30);
        const auto c = std::uint32_t(*middle % grid.columns), r = std::uint32_t(*middle / grid.columns);
        CHECK(with.cell(c, r).foam > without.cell(c, r).foam);
        CHECK(with.cell(c, r).depth == Approx(without.cell(c, r).depth));
    }
}

TEST_CASE("What stands in a river is where it is, whatever the cells, but its banks' walls aren't")
{
    for (const float cellSize : {1.0f, 2.0f}) {
        INFO("cells of " << cellSize << " m");
        const Scene scene = sceneOf(10, cellSize);
        REQUIRE(scene.grids.size() == 1);
        CHECK(scene.grids[0].standing.empty());
        const auto gridWith = [&](const Model &model) {
            const std::vector<PlacedModel> statics{place(model, ChannelX, 25, ChannelZ)};
            auto grids = findRiverGrids(scene.network, scene.bodies, scene.ground, cellSize, statics);
            REQUIRE(grids.size() == 1);
            return std::move(grids[0]);
        };
        const auto nearAt = [](const RiverGrid &grid, float x, float z) {
            const float part = grid.cellSize / float(RiverGrid::Parts);
            const auto column = std::size_t((x - grid.x) / part), row = std::size_t((z - grid.z) / part);
            return int(grid.standing.at(row * grid.columns * RiverGrid::Parts + column));
        };
        // One that ends just below the surface, and one that stands on the bed.
        for (const float bottom : {4.8f, -1.0f}) {
            const RiverGrid grid = gridWith(makeBox({-1, bottom, -1}, {1, 8, 1}));
            REQUIRE(grid.standing.size() == grid.ground.size() * RiverGrid::Parts * RiverGrid::Parts);
            CHECK(nearAt(grid, ChannelX, ChannelZ) == 255);
            const int close = nearAt(grid, ChannelX + 1.6f, ChannelZ);
            CHECK(close > 0);
            CHECK(close < 255);
            CHECK(nearAt(grid, ChannelX + 3.2f, ChannelZ) == 0);
            CHECK(nearAt(grid, ChannelX, ChannelZ - 3.2f) == 0);
        }
        // Only the walls of one, as the game has some pillars.
        Model walls = makeBox({-1, -1, -1}, {1, 8, 1}, false);
        auto &corners = walls.parts[0].corners;
        corners.erase(corners.begin(), corners.begin() + 6); // its top
        const RiverGrid walled = gridWith(walls);
        CHECK(std::ranges::any_of(walled.obstructed, [](float share) { return share > 0; }));
        REQUIRE(!walled.standing.empty());
        CHECK(nearAt(walled, ChannelX, ChannelZ) == 255);
        CHECK(nearAt(walled, ChannelX + 3.2f, ChannelZ) == 0);
        // Walls that face inwards are around something hollow, and what is open on a side isn't solid.
        Model hollow = walls;
        std::ranges::reverse(hollow.parts[0].corners);
        CHECK(gridWith(hollow).standing.empty());
        corners.erase(corners.begin(), corners.begin() + 6);
        CHECK(gridWith(walls).standing.empty());
        CHECK(gridWith(makeBox({-1, 5.2f, -1}, {1, 8, 1})).standing.empty()); // above the water
        CHECK(gridWith(makeBox({-1, -1, -60}, {1, 8, 60})).standing.empty()); // from bank to bank
    }
}

TEST_CASE("Rivers' places in the picture of them all are apart, and inside it")
{
    std::vector<RiverGrid> grids;
    for (const auto &[columns, rows] : {std::pair(5000u, 30u), std::pair(4000u, 700u), std::pair(9000u, 2u),
                                        std::pair(1u, 1u), std::pair(7000u, 40u)}) {
        RiverGrid &grid = grids.emplace_back();
        grid.columns = columns;
        grid.rows = rows;
    }
    const RiverAtlas atlas = placeRivers(grids);
    REQUIRE(atlas.places.size() == grids.size());
    const auto endOf = [&](std::size_t i) { // past its corners and the free texel
        return std::array{atlas.places[i][0] + grids[i].columns + 2,
                          atlas.places[i][1] + grids[i].rows + 2};
    };
    for (std::size_t i = 0; i < grids.size(); ++i) {
        CHECK(endOf(i)[0] <= atlas.width);
        CHECK(endOf(i)[1] <= atlas.height);
        for (std::size_t j = 0; j < i; ++j) {
            const bool isApart = endOf(i)[0] <= atlas.places[j][0] || endOf(j)[0] <= atlas.places[i][0]
                    || endOf(i)[1] <= atlas.places[j][1] || endOf(j)[1] <= atlas.places[i][1];
            CHECK(isApart);
        }
    }
    CHECK(placeRivers({}).places.empty());
}

TEST_CASE("What comes into a lake with a way out is led there around what is in between")
{
    // Water 2 m deep, with a wall across it that has a gap at one end.
    RiverGrid grid;
    grid.columns = 20;
    grid.rows = 10;
    grid.cellSize = 1;
    const std::size_t count = std::size_t(grid.columns) * grid.rows;
    const float none = std::numeric_limits<float>::quiet_NaN();
    grid.ground.assign(count, 0);
    grid.refilled.assign(count, 2);
    grid.held.assign(count, none);
    grid.ways.assign(count, {});
    for (std::uint32_t row = 0; row < grid.rows; ++row) {
        grid.held[grid.index(19, row)] = ShallowWater::Outlet;
        if (row < 8)
            grid.refilled[grid.index(10, row)] = none;
    }
    const std::vector<std::size_t> landing{grid.index(2, 1)};
    leadToOutlets(grid, landing, 4);
    // Along the ways from where it comes in, it gets to the outlet.
    float column = 2.5f, row = 1.5f;
    for (int step = 0; step < 200 && column < 19; ++step) {
        const std::size_t cell = grid.index(std::uint32_t(column), std::uint32_t(row));
        REQUIRE(!std::isnan(grid.refilled[cell]));
        const auto &way = grid.ways[cell];
        const float length = std::hypot(way[0], way[1]);
        REQUIRE(length > 0);
        CHECK(length <= 1.001f);
        row = std::clamp(row + way[1] / length * 0.5f, 0.5f, 9.5f);
        // Along the wall where the way leads against its end.
        const float next = std::clamp(column + way[0] / length * 0.5f, 0.5f, 19.5f);
        if (!std::isnan(grid.refilled[grid.index(std::uint32_t(next), std::uint32_t(row))]))
            column = next;
    }
    CHECK(column >= 19);
    // Faster through the gap than where the lake is wide.
    const auto lengthAt = [&grid](std::uint32_t c, std::uint32_t r) {
        const auto &way = grid.ways[grid.index(c, r)];
        return std::hypot(way[0], way[1]);
    };
    CHECK(lengthAt(10, 9) > lengthAt(16, 5));
    // Without a way out nothing is led anywhere.
    std::ranges::fill(grid.held, none);
    std::ranges::fill(grid.ways, std::array<float, 2>{});
    leadToOutlets(grid, landing, 4);
    CHECK(std::ranges::all_of(grid.ways, [](const auto &way) { return way[0] == 0 && way[1] == 0; }));
}

TEST_CASE("The lake at a river's head drifts to where its water leaves and stays full")
{
    const Scene scene = sceneOf(10, 2);
    REQUIRE(scene.grids.size() == 1);
    const RiverGrid &grid = scene.grids[0];
    ShallowWater water = startWater(grid);
    water.run(20);
    // The lake is left of its channel, which all of its water has to go through.
    std::size_t drifting = 0;
    for (int column = 3; column <= 12; ++column) {
        for (int row = 5; row <= 14; ++row) {
            const float x = (float(column) + 0.1f) * Cell, z = (float(row) + 0.1f) * Cell;
            const auto cell = cellAt(grid, x, z);
            REQUIRE(cell);
            REQUIRE(!std::isnan(grid.levels[*cell]));
            if (grid.runs[*cell])
                continue; // the river's own channel
            const std::array<float, 2> &way = grid.ways[*cell];
            CHECK(std::hypot(way[0], way[1]) > 0.1f);
            CHECK(std::hypot(way[0], way[1]) < 1);
            CHECK(way[0] > 0);
            const std::uint32_t c = std::uint32_t(*cell % grid.columns);
            const std::uint32_t r = std::uint32_t(*cell / grid.columns);
            CHECK(water.levelAt(c, r) == Approx(grid.levels[*cell]).margin(0.3));
            const ShallowWater::Cell &now = water.cell(c, r);
            drifting += now.speed[0] * way[0] + now.speed[1] * way[1] > 0 ? 1 : 0;
        }
    }
    CHECK(drifting > 0);
}

TEST_CASE("A wide lake between two falls drifts to the nearer one on each side")
{
    // From column 20 to 39, with a dam at both ends that it runs over far down into a pool.
    const PlayfieldGround ground = groundOf([](int column, int row) {
        if (row < 2 || row > 17)
            return 40.0f;
        return column >= 20 && column <= 39 ? 26.0f : 5.0f;
    });
    std::vector<WaterTriangle> planes;
    addPlane(planes, 20, 2, 39, 17, 30);
    addPlane(planes, 1, 2, 15, 17, 10);
    addPlane(planes, 44, 2, 58, 17, 10);
    const std::vector<WaterBody> bodies = findWaterBodies(planes, ground);
    const RiverNetwork network = findRiverNetwork(bodies, ground, Widest);
    REQUIRE(network.reaches.size() == 2);
    const std::vector<RiverGrid> grids = findRiverGrids(network, bodies, ground, Cell);
    REQUIRE(grids.size() == 1);
    const RiverGrid &grid = grids[0];
    ShallowWater water = startWater(grid);
    water.run(30);
    for (int row = 5; row <= 14; ++row) {
        for (const int column : {24, 26, 33, 35}) {
            const auto cell = cellAt(grid, (float(column) + 0.1f) * Cell, (float(row) + 0.1f) * Cell);
            REQUIRE(cell);
            const ShallowWater::Cell &now = water.cell(std::uint32_t(*cell % grid.columns),
                                                       std::uint32_t(*cell / grid.columns));
            CHECK(now.depth > 2);
            CHECK((column < 30 ? -now.speed[0] : now.speed[0]) > 0.05f);
        }
    }
}

TEST_CASE("Run on, a river's water stays full at the lake and runs towards its drop")
{
    const Scene scene = sceneOf(10, 2);
    REQUIRE(scene.grids.size() == 1);
    const RiverGrid &grid = scene.grids[0];
    ShallowWater water = startWater(grid);
    REQUIRE(water.columns() == grid.columns);
    REQUIRE(water.rows() == grid.rows);
    for (std::uint32_t row = 0; row < grid.rows; ++row) {
        for (std::uint32_t column = 0; column < grid.columns; ++column) {
            const std::size_t cell = grid.index(column, row);
            if (!std::isnan(grid.levels[cell]))
                CHECK(water.levelAt(column, row) == Approx(grid.levels[cell]));
            else
                CHECK(water.cell(column, row).depth == 0);
        }
    }

    water.run(20);
    const std::vector<RiverPath::Point> &points = scene.network.reaches[0].points;
    for (std::uint32_t row = 0; row < grid.rows; ++row) {
        for (std::uint32_t column = 0; column < grid.columns; ++column) {
            const std::size_t cell = grid.index(column, row);
            const ShallowWater::Cell &now = water.cell(column, row);
            REQUIRE(std::isfinite(now.depth));
            REQUIRE(std::isfinite(now.speed[0]));
            REQUIRE(std::isfinite(now.speed[1]));
            // What is kept stays as it was, and an outlet empty.
            if (grid.held[cell] == ShallowWater::Outlet)
                CHECK(now.depth == 0);
            else if (!std::isnan(grid.held[cell]))
                CHECK(water.levelAt(column, row) == Approx(grid.held[cell]));
        }
    }
    // In the channel the water runs the reach's way, and there still is water.
    const RiverPath::Point &middle = points[points.size() / 2];
    const auto cell = cellAt(grid, middle.x, middle.z);
    REQUIRE(cell);
    const ShallowWater::Cell &there =
            water.cell(std::uint32_t(*cell % grid.columns), std::uint32_t(*cell / grid.columns));
    CHECK(there.depth > 0.1f);
    CHECK(there.speed[0] * middle.way[0] + there.speed[1] * middle.way[1] > 0.05f);
}

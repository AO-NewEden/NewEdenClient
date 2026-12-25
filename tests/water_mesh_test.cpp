// SPDX-License-Identifier: GPL-3.0-only
#include "water_mesh.h"

#include "fall_lip.h"
#include "river_path.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <utility>

using namespace neweden;
using Catch::Approx;

namespace {

constexpr float Cell = 2;
constexpr int Columns = 60;
constexpr int Rows = 20;

// A lake at 30, wide, with a channel out of it from column 15 on that falls off a cliff at column
// 30 into a pool at 10.
float heightAt(int column, int row)
{
    if (column <= 14)
        return column >= 1 && row >= 2 && row <= 17 ? 25.0f : 40.0f;
    if (column <= 30)
        return row >= 8 && row <= 11 ? 27.0f : 40.0f;
    return row >= 3 && row <= 16 && column <= 57 ? 5.0f : 40.0f;
}

struct Scene
{
    PlayfieldGround ground;
    std::vector<WaterBody> bodies;
    std::vector<RiverGrid> grids;
    std::vector<ShallowWater::Cell> water; // of the first grid, once it runs
};

WaterMesh meshOf(const Scene &scene, std::span<WaterCut> cuts = {})
{
    return buildWaterMesh(scene.bodies, scene.ground, scene.grids, {}, cuts);
}

Scene scene()
{
    Scene scene;
    scene.ground.cellsAcross = Columns - 1;
    scene.ground.cellsDown = Rows - 1;
    scene.ground.cellSize = Cell;
    scene.ground.gridWidth = Columns;
    scene.ground.gridHeight = Rows;
    for (int row = 0; row < Rows; ++row) {
        for (int column = 0; column < Columns; ++column)
            scene.ground.heights.push_back(heightAt(column, row));
    }
    std::vector<WaterTriangle> water;
    const auto addPlane = [&water](float x0, float z0, float x1, float z1, float level) {
        water.push_back({StillLiquid::Plain, {{{x0, level, z0}, {x1, level, z0}, {x1, level, z1}}}});
        water.push_back({StillLiquid::Plain, {{{x0, level, z0}, {x1, level, z1}, {x0, level, z1}}}});
    };
    addPlane(2, 6, 60, 32, 30);
    addPlane(62, 6, 114, 32, 10);
    scene.bodies = findWaterBodies(water, scene.ground);
    scene.grids = findRiverGrids(findRiverNetwork(scene.bodies, scene.ground, 12), scene.bodies,
                                 scene.ground, 1);
    for (RiverGrid &grid : scene.grids) {
        ShallowWater solver = startWater(grid);
        solver.run(20);
        std::vector<ShallowWater::Cell> water;
        for (std::uint32_t row = 0; row < grid.rows; ++row) {
            for (std::uint32_t column = 0; column < grid.columns; ++column)
                water.push_back(solver.cell(column, row));
        }
        setLevels(grid, water);
        if (&grid == &scene.grids.front())
            scene.water = std::move(water);
    }
    return scene;
}

using Edge = std::pair<std::uint32_t, std::uint32_t>;

// The edges that only one triangle has, by the mesh's vertices.
std::vector<Edge> openEdges(const WaterMesh &mesh)
{
    std::map<Edge, int> count;
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        for (std::size_t k = 0; k < 3; ++k) {
            const std::uint32_t a = mesh.indices[i + k], b = mesh.indices[i + (k + 1) % 3];
            ++count[std::minmax(a, b)];
        }
    }
    std::vector<Edge> open;
    for (const auto &[edge, times] : count) {
        CHECK(times <= 2);
        if (times == 1)
            open.push_back(edge);
    }
    return open;
}

// Whether the mesh covers a place, seen from above.
bool covers(const WaterMesh &mesh, float x, float z)
{
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const auto &a = mesh.vertices[mesh.indices[i]], &b = mesh.vertices[mesh.indices[i + 1]],
                   &c = mesh.vertices[mesh.indices[i + 2]];
        const auto side = [x, z](const auto &p, const auto &q) {
            return (q.x - p.x) * (z - p.z) - (q.z - p.z) * (x - p.x);
        };
        if (side(a, b) <= 0 && side(b, c) <= 0 && side(c, a) <= 0)
            return true;
    }
    return false;
}

FallGuide guide()
{
    // As the game has it: from the plane's own level, short of the cliff's edge.
    return {{1, 0}, {{58, 30}, {64, 10}}, {{58, 16, 22}, {64, 16, 22}}, 10.0f};
}

} // namespace

TEST_CASE("The lake and the river that leaves it are one surface")
{
    const Scene all = scene();
    REQUIRE(all.grids.size() == 1);
    const WaterMesh mesh = meshOf(all);
    REQUIRE_FALSE(mesh.indices.empty());
    std::set<std::int32_t> kinds;
    for (const WaterMesh::Vertex &vertex : mesh.vertices)
        kinds.insert(vertex.grid);
    CHECK(kinds == std::set<std::int32_t>{-1, 0}); // some of both, or there is nothing to join
    // Wherever its surface ends, the ground or the river's own drop does it: never open water.
    for (const auto &[from, to] : openEdges(mesh)) {
        const auto &a = mesh.vertices[from], &b = mesh.vertices[to];
        const float x = (a.x + b.x) / 2, z = (a.z + b.z) / 2;
        INFO("the edge at " << x << ", " << z);
        const float level = std::min(a.level, b.level);
        // Up to a cell of the river's from the shore, as the ground's height there is.
        const float half = 0.5f;
        const float ground = std::max({groundHeightAt(all.ground, x, z),
                                       groundHeightAt(all.ground, x - half, z),
                                       groundHeightAt(all.ground, x + half, z),
                                       groundHeightAt(all.ground, x, z - half),
                                       groundHeightAt(all.ground, x, z + half)});
        const bool isInBank = ground >= level - 0.01f;
        const bool isAtDrop = x >= 58 && x <= 70;
        CHECK((isInBank || isAtDrop));
    }
}

TEST_CASE("Every triangle of the water faces up")
{
    const WaterMesh mesh = meshOf(scene());
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const auto &a = mesh.vertices[mesh.indices[i]], &b = mesh.vertices[mesh.indices[i + 1]],
                   &c = mesh.vertices[mesh.indices[i + 2]];
        CHECK((b.x - a.x) * (c.z - a.z) - (c.x - a.x) * (b.z - a.z) < 0);
    }
}

TEST_CASE("All of a body's water has a surface")
{
    const WaterMesh mesh = meshOf(scene());
    for (const auto &[x, z] : {std::pair(5.3f, 9.1f), std::pair(20.7f, 30.3f), std::pair(27.9f, 19.1f),
                               std::pair(40.3f, 18.7f), std::pair(90.1f, 20.3f)}) {
        INFO("at " << x << ", " << z);
        CHECK(covers(mesh, x, z));
    }
    CHECK_FALSE(covers(mesh, 40.3f, 4.1f)); // on the land beside the channel
}

TEST_CASE("Where two rivers' grids overlap, each has a surface wherever its own water is")
{
    // A second river's grid over the same ground, whose water is the pool under the cliff.
    Scene all = scene();
    const RiverGrid upper = all.grids.front();
    RiverGrid lower = upper;
    lower.body = upper.body == 0 ? 1 : 0;
    constexpr float None = std::numeric_limits<float>::quiet_NaN();
    std::ranges::fill(lower.held, None);
    std::ranges::fill(lower.refilled, None);
    for (std::size_t cell = 0; cell < lower.ground.size(); ++cell)
        lower.levels[cell] = lower.ground[cell] < 10 ? 10 : None;
    // Whichever of them comes first.
    for (const auto &grids : {std::vector{upper, lower}, std::vector{lower, upper}}) {
        all.grids = grids;
        const WaterMesh mesh = meshOf(all);
        for (std::size_t g = 0; g < grids.size(); ++g) {
            WaterMesh own; // that river's part of it
            own.vertices = mesh.vertices;
            for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                if (mesh.vertices[mesh.indices[i]].grid == std::int32_t(g))
                    own.indices.insert(own.indices.end(), {mesh.indices[i], mesh.indices[i + 1],
                                                           mesh.indices[i + 2]});
            }
            const RiverGrid &grid = grids[g];
            int wet = 0, missing = 0;
            for (std::uint32_t row = 0; row < grid.rows; ++row) {
                for (std::uint32_t column = 0; column < grid.columns; ++column) {
                    const std::size_t cell = grid.index(column, row);
                    if (!std::isnan(grid.held[cell]) || !(grid.levels[cell] > grid.ground[cell]))
                        continue;
                    ++wet;
                    missing += !covers(own, grid.x + (float(column) + 0.4f) * grid.cellSize,
                                       grid.z + (float(row) + 0.3f) * grid.cellSize);
                }
            }
            INFO("river " << g << " of the two, the first of body " << grids.front().body);
            CHECK(wet > 0);
            CHECK(missing == 0);
        }
    }
}

TEST_CASE("A film of water that has run over the banks has no surface")
{
    Scene all = scene();
    const WaterMesh before = meshOf(all);
    int wetted = 0;
    for (RiverGrid &grid : all.grids) {
        for (std::size_t cell = 0; cell < grid.levels.size(); ++cell) {
            if (std::isnan(grid.levels[cell]) && std::isnan(grid.held[cell])) {
                grid.levels[cell] = grid.ground[cell] + 0.05f;
                ++wetted;
            }
        }
    }
    CHECK(wetted > 0);
    CHECK(meshOf(all).indices.size() == before.indices.size());
}

TEST_CASE("Beside a fall's surface the river goes on to the lip, and shares its sides")
{
    const Scene all = scene();
    WaterCut cut;
    cut.way = {1, 0};
    cut.along = 56.4f;
    cut.end = 66;
    cut.above = 20;
    // Narrower than the river, which is 8 metres wide there.
    for (float across = 17.1f; across <= 20.9f; across += 0.3f)
        cut.columns.push_back(across);
    for (int i = 0; i <= 4; ++i)
        cut.rows.push_back(cut.along + 0.5f * float(i));
    const WaterMesh mesh = meshOf(all, {&cut, 1});
    CHECK(covers(mesh, 57.3f, 16.4f));
    CHECK(covers(mesh, 57.3f, 21.6f));
    CHECK_FALSE(covers(mesh, 57.3f, 19.1f)); // the fall's own
    CHECK(std::ranges::is_sorted(cut.rows));
    for (const float side : {cut.columns.front(), cut.columns.back()}) {
        for (const float row : cut.rows) {
            INFO("the side at " << side << ", " << row << " along");
            CHECK(std::ranges::any_of(mesh.vertices, [&](const WaterMesh::Vertex &vertex) {
                return std::abs(vertex.x - row) < 0.01f && std::abs(vertex.z - side) < 0.01f;
            }));
        }
    }
}

TEST_CASE("The water that a fall lands in stands as high as its own river has it")
{
    Scene all = scene();
    RiverGrid pool = all.grids.front();
    std::ranges::fill(pool.refilled, 10.0f);
    for (std::size_t cell = 0; cell < pool.ground.size(); ++cell)
        pool.levels[cell] = pool.ground[cell] < 10 ? 11.0f : std::numeric_limits<float>::quiet_NaN();
    const auto level = poolUnder(pool, guide());
    REQUIRE(level);
    CHECK(level->average == Approx(11));
    CHECK(level->highest >= level->average);
    std::ranges::fill(pool.levels, std::numeric_limits<float>::quiet_NaN());
    CHECK_FALSE(poolUnder(pool, guide())); // dry
    // A river that runs beside the fall's foot, higher than its lip, is no pool of it.
    std::ranges::fill(pool.refilled, 35.0f);
    std::ranges::fill(pool.levels, 45.0f);
    CHECK_FALSE(poolUnder(pool, guide()));
    CHECK_FALSE(pourFall(pool, guide(), 10));
}

TEST_CASE("A river comes to its fall lower than the lake it leaves, at the ground's own edge")
{
    const Scene all = scene();
    const auto lip = findFallLip(guide(), all.grids.front(), all.water);
    REQUIRE(lip);
    CHECK(lip->level < 30);
    CHECK(lip->level > 27);
    CHECK(lip->along >= 57);
    CHECK(lip->along <= 62);
    CHECK(lip->left >= 14);
    CHECK(lip->right <= 24);
    const FallGuide fall = fallFrom(guide(), *lip);
    CHECK(fall.profile.front()[1] == Approx(lip->level));
    CHECK(fall.profile.back()[1] == Approx(10));
    for (std::size_t i = 1; i < fall.profile.size(); ++i) {
        CHECK(fall.profile[i][0] > fall.profile[i - 1][0]);
        CHECK(fall.profile[i][1] < fall.profile[i - 1][1]);
    }
}

TEST_CASE("A river goes over its fall with its whole depth, however the drop pulls its last cell down")
{
    Scene all = scene();
    const RiverGrid &grid = all.grids.front();
    const auto before = findFallLip(guide(), grid, all.water);
    REQUIRE(before);
    const auto edge = std::uint32_t((before->along - grid.x) / grid.cellSize);
    double deepest = 0;
    for (std::uint32_t row = 0; row < grid.rows; ++row) {
        deepest = std::max(deepest, double(all.water[grid.index(edge - 1, row)].depth));
        // Faster and shallower, as it is right at the edge: as much runs through.
        ShallowWater::Cell &last = all.water[grid.index(edge, row)];
        last.depth /= 3;
        last.speed[0] *= 3;
    }
    const auto lip = findFallLip(guide(), grid, all.water);
    REQUIRE(lip);
    CHECK(lip->along == Approx(before->along));
    CHECK(lip->level == Approx(before->level).margin(0.1));
    CHECK(std::ranges::max(lip->flow, {}, &LipFlow::depth).depth == Approx(deepest).epsilon(0.25));
}

TEST_CASE("A film on the rock beside a river is no part of its fall, and doesn't raise it")
{
    Scene all = scene();
    const RiverGrid &grid = all.grids.front();
    const auto before = findFallLip(guide(), grid, all.water);
    REQUIRE(before);
    REQUIRE(std::ranges::any_of(before->flow, [](const LipFlow &strip) { return strip.depth > 1; }));
    // All the dry ground near the river above the fall.
    const auto edge = std::uint32_t((before->along - grid.x) / grid.cellSize);
    for (std::uint32_t row = 0; row < grid.rows; ++row) {
        for (std::uint32_t column = 0; column <= edge; ++column) {
            ShallowWater::Cell &cell = all.water[grid.index(column, row)];
            if (ShallowWater::isDry(cell.depth))
                cell.depth = 0.2f;
        }
    }
    const auto lip = findFallLip(guide(), grid, all.water);
    REQUIRE(lip);
    CHECK(lip->left == Approx(before->left).margin(1));
    CHECK(lip->right == Approx(before->right).margin(1));
    CHECK(lip->level <= before->level + 0.1f);
}

TEST_CASE("Water in the lee of a rock beside a river is no part of its fall")
{
    Scene all = scene();
    RiverGrid &grid = all.grids.front();
    const auto before = findFallLip(guide(), grid, all.water);
    REQUIRE(before);
    // Deep water at the edge itself on both sides of the channel, with rock before it that stands
    // well out of the river.
    const auto edge = std::uint32_t((before->along - grid.x) / grid.cellSize);
    for (std::uint32_t row = 0; row < grid.rows; ++row) {
        const float middle = grid.z + (float(row) + 0.5f) * grid.cellSize;
        if (middle > before->left - grid.cellSize && middle < before->right + grid.cellSize)
            continue;
        for (std::uint32_t column = 0; column < edge; ++column) {
            grid.ground[grid.index(column, row)] = before->level + 6;
            all.water[grid.index(column, row)] = {};
        }
        grid.ground[grid.index(edge, row)] = before->level - 2;
        all.water[grid.index(edge, row)] = {.depth = 2, .speed = {0.4f, 0}};
    }
    const auto lip = findFallLip(guide(), grid, all.water);
    REQUIRE(lip);
    CHECK(lip->left >= before->left - grid.cellSize);
    CHECK(lip->right <= before->right + grid.cellSize);
}

TEST_CASE("All the water that a river brings comes over its fall's lip")
{
    const Scene all = scene();
    const RiverGrid &grid = all.grids.front();
    const auto lip = findFallLip(guide(), grid, all.water);
    REQUIRE(lip);
    REQUIRE(lip->flow.size() > 1);
    CHECK(lip->flow.front().across == Approx(lip->left));
    CHECK(lip->flow.back().across == Approx(lip->right));
    for (std::size_t i = 0; i < lip->flow.size(); ++i) {
        const LipFlow &strip = lip->flow[i];
        if (i > 0)
            CHECK(strip.across - lip->flow[i - 1].across == Approx(LipFlow::Width));
        CHECK(strip.depth >= 0);
        CHECK(strip.along >= 0);
    }
    // What runs through a line across the channel, just before the edge: it's refilled all along.
    const auto column = std::uint32_t((lip->along - 2 - grid.x) / grid.cellSize);
    double brought = 0;
    for (std::uint32_t row = 0; row < grid.rows; ++row) {
        const ShallowWater::Cell &cell = all.water[grid.index(column, row)];
        brought += double(cell.depth) * cell.speed[0] * grid.cellSize;
    }
    REQUIRE(brought > 1);
    CHECK(dischargeOf(lip->flow) == Approx(brought).epsilon(0.1));
}

TEST_CASE("The river's surface ends at a fall's cut, with a vertex at each of its columns")
{
    const Scene all = scene();
    WaterCut cut;
    cut.way = {1, 0};
    cut.along = 57.4f;
    cut.end = 66;
    cut.above = 20;
    for (float across = 16.1f; across <= 21.9f; across += 0.3f)
        cut.columns.push_back(across);
    const std::vector<float> asked = cut.columns;
    const WaterMesh mesh = meshOf(all, {&cut, 1});
    CHECK(std::ranges::is_sorted(cut.columns));
    for (const float column : asked) {
        const bool isKept = std::ranges::any_of(
                cut.columns, [column](float one) { return std::abs(one - column) < 0.01f; });
        CHECK(isKept);
    }
    for (const float column : cut.columns) {
        INFO("the column at " << column);
        const bool isShared = std::ranges::any_of(mesh.vertices, [&](const WaterMesh::Vertex &vertex) {
            return std::abs(vertex.x - cut.along) < 0.01f && std::abs(vertex.z - column) < 0.01f;
        });
        CHECK(isShared);
    }
    CHECK(covers(mesh, 57.2f, 19.1f));
    CHECK_FALSE(covers(mesh, 58.1f, 19.1f)); // the fall's from there on
    CHECK(covers(mesh, 90.1f, 20.3f)); // the pool isn't
    // No vertex of the river's lies on the line between two columns.
    for (const WaterMesh::Vertex &vertex : mesh.vertices) {
        if (std::abs(vertex.x - cut.along) > 0.01f || vertex.z < cut.columns.front()
            || vertex.z > cut.columns.back())
            continue;
        const bool isColumn = std::ranges::any_of(
                cut.columns, [&vertex](float one) { return std::abs(one - vertex.z) < 0.01f; });
        CHECK(isColumn);
    }
}

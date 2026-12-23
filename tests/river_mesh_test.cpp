// SPDX-License-Identifier: GPL-3.0-only
#include "river_mesh.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace neweden;
using Catch::Approx;

namespace {

// A path of count points a metre apart that bends to the left, wide left and right metres.
RiverPath bendingPath(std::size_t count, float left, float right)
{
    RiverPath path;
    float x = 100, z = 200;
    for (std::size_t i = 0; i < count; ++i) {
        const float angle = 0.03f * float(i);
        RiverPath::Point point;
        point.x = x;
        point.z = z;
        point.level = 30 - 0.01f * float(i);
        point.way = {std::cos(angle), std::sin(angle)};
        point.left = left;
        point.right = right;
        path.points.push_back(point);
        x += point.way[0];
        z += point.way[1];
    }
    return path;
}

const RiverMesh::Vertex &corner(const RiverMesh &mesh, std::size_t i)
{
    return mesh.vertices[mesh.corners[i]];
}

} // namespace

TEST_CASE("A waterway's strip covers its path from bank to bank, facing up")
{
    const RiverPath path = bendingPath(41, 3, 5);
    const RiverMesh mesh = buildRiverMesh(path, 4, 1);
    REQUIRE(mesh.corners.size() % 3 == 0);
    // Two triangles for each square between two of the path's points.
    CHECK(mesh.corners.size() == (path.points.size() - 1) * 4 * 6);
    for (std::size_t i = 0; i + 2 < mesh.corners.size(); i += 3) {
        const auto &a = corner(mesh, i).place, &b = corner(mesh, i + 1).place,
                   &c = corner(mesh, i + 2).place;
        // The height of the cross product of its sides: up for a front that faces up.
        const float up = (b[2] - a[2]) * (c[0] - a[0]) - (b[0] - a[0]) * (c[2] - a[2]);
        CHECK(up > 0);
    }
    // Its edges lie a metre past each bank of the path's points, at the water's level.
    for (std::size_t step = 0; step < mesh.steps; ++step) {
        for (std::size_t row = 0; row <= mesh.rowsInStep; ++row) {
            const std::size_t at = std::min(step * mesh.rowsInStep + row, path.points.size() - 1);
            const RiverPath::Point &point = path.points[at];
            const auto &left = mesh.vertices[mesh.vertexOf(step, row, 0)].place;
            const auto &right = mesh.vertices[mesh.vertexOf(step, row, mesh.squaresAcross)].place;
            CHECK(std::hypot(left[0] - point.x, left[2] - point.z) == Approx(4).margin(1e-3));
            CHECK(std::hypot(right[0] - point.x, right[2] - point.z) == Approx(6).margin(1e-3));
            CHECK(left[1] == point.level);
            CHECK(right[1] == point.level);
            // The left bank is to the left of the way it runs.
            CHECK((left[0] - point.x) * -point.way[1] + (left[2] - point.z) * point.way[0] > 0);
        }
    }
}

TEST_CASE("Where one step of a strip ends and the next begins, the two are in the same place")
{
    const RiverMesh mesh = buildRiverMesh(bendingPath(41, 3, 5), 4, 1);
    REQUIRE(mesh.steps > 1);
    for (std::size_t step = 0; step + 1 < mesh.steps; ++step) {
        for (std::size_t column = 0; column <= mesh.squaresAcross; ++column) {
            const RiverMesh::Vertex &end = mesh.vertices[mesh.vertexOf(step, mesh.rowsInStep, column)];
            const RiverMesh::Vertex &begin = mesh.vertices[mesh.vertexOf(step + 1, 0, column)];
            CHECK(end.place == begin.place);
            CHECK(end.way == begin.way);
        }
    }
}

TEST_CASE("Each step of a strip has a square of the maps to itself")
{
    const RiverMesh mesh = buildRiverMesh(bendingPath(41, 3, 5), 4, 1);
    REQUIRE(mesh.mapSide * mesh.mapSide >= mesh.steps);
    const float square = 1.0f / float(mesh.mapSide);
    const std::size_t cornersInStep = mesh.rowsInStep * mesh.squaresAcross * 6;
    for (std::size_t i = 0; i < mesh.corners.size(); ++i) {
        const std::size_t step = i / cornersInStep;
        const RiverMesh::Vertex &vertex = corner(mesh, i);
        const float x = float(step / mesh.mapSide) * square;
        const float y = float(step % mesh.mapSide) * square;
        CHECK(vertex.mapPlace[0] >= x - 1e-5f);
        CHECK(vertex.mapPlace[0] <= x + square + 1e-5f);
        CHECK(vertex.mapPlace[1] >= y - 1e-5f);
        CHECK(vertex.mapPlace[1] <= y + square + 1e-5f);
        // Across the river it runs from 0 to 1, and along it by a step for each step.
        CHECK(vertex.across[0] >= 0);
        CHECK(vertex.across[0] <= 1);
        CHECK(vertex.across[1] >= float(step) - 1e-5f);
        CHECK(vertex.across[1] <= float(step + 1) + 1e-5f);
    }
}

TEST_CASE("A step of a strip is about as long as the river is wide")
{
    const RiverPath path = bendingPath(41, 3, 5);
    const RiverMesh mesh = buildRiverMesh(path, 4, 1);
    // 8 metres wide, with a point every metre.
    CHECK(mesh.rowsInStep == 8);
    CHECK(mesh.steps == 5);
}

TEST_CASE("A path too short to be a waterway has no strip")
{
    CHECK(buildRiverMesh(bendingPath(1, 3, 5)).vertices.empty());
    CHECK(buildRiverMesh(RiverPath()).corners.empty());
}

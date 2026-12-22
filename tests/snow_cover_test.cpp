// SPDX-License-Identifier: GPL-3.0-only
#include "snow_cover.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>

using namespace neweden;
using Catch::Approx;

namespace {

using Point = std::array<float, 3>;

constexpr float Height = 3;

// A level square face side metres wide from 0, at height, facing up (or down), tilted about the
// z axis by turn radians, added to the model as a part of its own.
void addFace(Model &model, float side, float height = Height, bool down = false, float turn = 0,
             std::size_t material = 0)
{
    Model::Part &part = model.parts.emplace_back();
    part.material = material;
    for (const auto &[x, z] : {std::pair{0.0f, 0.0f}, {side, 0.0f}, {side, side}, {0.0f, side}}) {
        Model::Vertex vertex;
        vertex.position = {x * std::cos(turn), height + x * std::sin(turn), z};
        part.vertices.push_back(vertex);
    }
    // The front is the side from which the corners run anticlockwise; with x east and z north,
    // seen from above, a, b, c, d run clockwise, so this order faces up.
    if (down)
        part.corners = {0, 1, 2, 0, 2, 3};
    else
        part.corners = {0, 2, 1, 0, 3, 2};
}

Model roof(float side, float height = Height)
{
    Model model;
    model.materials.emplace_back();
    addFace(model, side, height);
    return model;
}

float highest(const SnowCoverMesh &cover, std::size_t axis = 1)
{
    float result = -1e9f;
    for (const Point &p : cover.positions)
        result = std::max(result, p[axis]);
    return result;
}

Point frontOf(const SnowCoverMesh &cover, std::size_t triangle)
{
    const Point &a = cover.positions[cover.corners[triangle * 3]];
    const Point &b = cover.positions[cover.corners[triangle * 3 + 1]];
    const Point &c = cover.positions[cover.corners[triangle * 3 + 2]];
    const Point u{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const Point v{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    return {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
}

} // namespace

TEST_CASE("A large open roof gets snow as deep as it can lie, with its front out")
{
    constexpr float Side = 8;
    const SnowCoverMesh cover = makeSnowCover(roof(Side), {0, 1, 0}, 1);
    REQUIRE(!cover.corners.empty());
    REQUIRE(cover.positions.size() == cover.normals.size());
    REQUIRE(cover.positions.size() == cover.heights.size());
    CHECK(highest(cover) == Approx(Height + SnowCover::Depth).margin(0.05));
    for (std::size_t t = 0; t < cover.corners.size() / 3; ++t) {
        const Point &a = cover.positions[cover.corners[t * 3]];
        // Over the middle of the roof, the cover's top faces up, and nothing of it is under it.
        if (a[0] > 1 && a[0] < Side - 1 && a[2] > 1 && a[2] < Side - 1) {
            CHECK(a[1] > Height + SnowCover::Depth / 2);
            CHECK(frontOf(cover, t)[1] > 0);
        }
    }
    for (std::size_t v = 0; v < cover.positions.size(); ++v) {
        CHECK(std::abs(std::hypot(cover.normals[v][0], cover.normals[v][1], cover.normals[v][2])
                       - 1)
              < 0.001f);
        CHECK(cover.heights[v] > 0);
    }
}

TEST_CASE("The snow's edges are round, and it reaches no further than its softness past the roof")
{
    constexpr float Side = 8;
    const SnowCoverMesh cover = makeSnowCover(roof(Side), {0, 1, 0}, 1);
    float atEdge = -1e9f;
    for (const Point &p : cover.positions) {
        CHECK(p[0] > -3 * SnowCover::Softness);
        CHECK(p[0] < Side + 3 * SnowCover::Softness);
        if (std::abs(p[0]) < 0.05f && p[2] > 1 && p[2] < Side - 1)
            atEdge = std::max(atEdge, p[1]);
    }
    CHECK(atEdge > Height);
    CHECK(atEdge < Height + SnowCover::Depth * 0.8f);
}

TEST_CASE("Nothing lies where something of the model is over it")
{
    Model model = roof(8);
    addFace(model, 4, Height + 3); // a lid over part of the roof, facing down
    model.parts.back().corners = {0, 1, 2, 0, 2, 3};
    const SnowCoverMesh cover = makeSnowCover(model, {0, 1, 0}, 1);
    for (const Point &p : cover.positions) {
        if (p[0] > 0.5f && p[0] < 3.5f && p[2] > 0.5f && p[2] < 3.5f)
            CHECK(p[1] > Height + 3);
    }
}

TEST_CASE("Faces that point down, see-through or cut-out parts, and steep slopes carry no snow")
{
    Model::Material glass;
    glass.blend = Model::Blend::Alpha;
    Model::Material leaves;
    leaves.cutoff = 128;
    Model down;
    down.materials.emplace_back();
    addFace(down, 8, Height, true);
    Model seeThrough;
    seeThrough.materials.push_back(glass);
    addFace(seeThrough, 8);
    Model cutOut;
    cutOut.materials.push_back(leaves);
    addFace(cutOut, 8);
    Model steep;
    steep.materials.emplace_back();
    addFace(steep, 8, Height, false, 0.8f); // about 46 degrees
    for (const Model *model : {&down, &seeThrough, &cutOut, &steep})
        CHECK(makeSnowCover(*model, {0, 1, 0}, 1).corners.empty());
}

TEST_CASE("A smaller patch carries less snow")
{
    const float large = highest(makeSnowCover(roof(8), {0, 1, 0}, 1));
    const float small = highest(makeSnowCover(roof(1.5f), {0, 1, 0}, 1));
    CHECK(small - Height < (large - Height) / 2);
}

TEST_CASE("Snow lies along the world's up, at the model's size")
{
    // The roof turned on its side, in the plane x = 0: its front faces down the model's x, which
    // is up where it stands.
    Model model;
    model.materials.emplace_back();
    addFace(model, 8, Height, false, float(M_PI / 2));
    const SnowCoverMesh side = makeSnowCover(model, {-1, 0, 0}, 1);
    REQUIRE(!side.corners.empty());
    float lowestX = 1e9f;
    for (const Point &p : side.positions)
        lowestX = std::min(lowestX, p[0]);
    CHECK(lowestX == Approx(-SnowCover::Depth).margin(0.05));

    // A model whose units are 2 metres gets half as many units of snow.
    const SnowCoverMesh twice = makeSnowCover(roof(4), {0, 1, 0}, 2);
    CHECK(highest(twice) == Approx(Height + SnowCover::Depth / 2).margin(0.03));
}

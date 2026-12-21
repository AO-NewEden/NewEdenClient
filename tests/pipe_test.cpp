// SPDX-License-Identifier: GPL-3.0-only
#include "pipe.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

using namespace neweden;
using Catch::Approx;

namespace {

constexpr int Sides = 6;
constexpr float Radius = 0.1f;

// Goes 2 metres up, and then 1 metre towards the north. Every face has vertices of its own.
Model::Part bentPipe()
{
    const auto point = [](int ring, int side) -> std::array<float, 3> {
        const float turn = float(side % Sides) * 2 * std::numbers::pi_v<float> / Sides;
        const float x = Radius * std::cos(turn), out = Radius * std::sin(turn);
        switch (ring) {
        case 0:
            return {x, 0, out};
        case 1:
            return {x, 2 - out, out};
        default:
            return {x, 2 - out, 1};
        }
    };
    Model::Part part;
    for (int ring = 0; ring < 2; ++ring) {
        for (int side = 0; side < Sides; ++side) {
            const auto first = std::uint16_t(part.vertices.size());
            for (const auto &[r, s] : {std::pair{ring, side}, {ring, side + 1}, {ring + 1, side + 1},
                                       {ring + 1, side}})
                part.vertices.push_back({point(r, s), {}, {}});
            for (const int corner : {0, 1, 2, 0, 2, 3})
                part.corners.push_back(std::uint16_t(first + corner));
        }
    }
    return part;
}

} // namespace

TEST_CASE("A pipe's texture goes around it once, and along it in metres")
{
    Model::Part pipe = bentPipe();
    const Model::Part before = pipe;
    REQUIRE(wrapPipe(pipe, 5));
    REQUIRE(pipe.corners.size() == before.corners.size());
    float last = 0;
    for (const Model::Vertex &vertex : pipe.vertices) {
        if (vertex.position[1] == 0)
            REQUIRE(vertex.texturePlace[1] == Approx(5));
        last = std::max(last, vertex.texturePlace[1]);
    }
    REQUIRE(last == Approx(8).margin(0.01));

    float around = 0; // of the lower end's edges
    for (std::size_t i = 0; i < pipe.corners.size(); i += 3) {
        for (std::size_t k = 0; k < 3; ++k) {
            const Model::Vertex &a = pipe.vertices[pipe.corners[i + k]];
            const Model::Vertex &b = pipe.vertices[pipe.corners[i + (k + 1) % 3]];
            REQUIRE(a.position == before.vertices[before.corners[i + k]].position);
            const float step = std::abs(a.texturePlace[0] - b.texturePlace[0]);
            REQUIRE(step < 0.25f); // no triangle has the whole picture squeezed into it
            if (a.position[1] == 0 && b.position[1] == 0)
                around += step;
        }
    }
    REQUIRE(around == Approx(1));
}

TEST_CASE("Only pipes are wrapped")
{
    Model::Part closed = bentPipe();
    const auto top = std::uint16_t(closed.vertices.size());
    closed.vertices.push_back({{0, 2, 1}, {}, {}});
    for (std::uint16_t side = Sides; side < 2 * Sides; ++side) { // a lid
        for (const int corner : {side * 4 + 3, side * 4 + 2, int(top)})
            closed.corners.push_back(std::uint16_t(corner));
    }
    REQUIRE_FALSE(wrapPipe(closed));

    Model::Part flat;
    flat.vertices = {{{0, 0, 0}, {}, {}}, {{1, 0, 0}, {}, {}}, {{0, 1, 0}, {}, {}}};
    flat.corners = {0, 1, 2};
    REQUIRE_FALSE(wrapPipe(flat));

    flat.corners = {0, 1, 7};
    REQUIRE_FALSE(wrapPipe(flat));
    flat.corners.clear();
    REQUIRE_FALSE(wrapPipe(flat));
}

TEST_CASE("A model without a listed pipe stays as it is")
{
    Model model;
    model.materials.resize(1);
    model.parts = {bentPipe()};
    separatePipes(0, model);
    REQUIRE(model.parts.size() == 1);
    REQUIRE(model.materials.size() == 1);
}

// SPDX-License-Identifier: GPL-3.0-only
#include "lamp.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace neweden;
using Catch::Approx;

namespace {

constexpr std::uint32_t Cover = 6190;
constexpr std::uint32_t Pole = 5969;

// Two square metres at the given height that face down, or up and down.
Model::Part plate(std::size_t material, float height, bool twoSided)
{
    Model::Part part;
    part.material = material;
    for (const auto &[x, z] : {std::pair{0.0f, 0.0f}, {2.0f, 0.0f}, {2.0f, 1.0f}, {0.0f, 1.0f}})
        part.vertices.push_back({{x, height, z}, {0, -1, 0}, {}});
    part.corners = {0, 1, 2, 0, 2, 3};
    if (twoSided)
        part.corners.insert(part.corners.end(), {0, 2, 1, 0, 3, 2});
    return part;
}

Model lamp(bool twoSided = false)
{
    Model model;
    model.materials.resize(2);
    model.materials[0].textures = {Pole};
    model.materials[0].emissive = {1, 1, 1};
    model.materials[1].textures = {Cover};
    model.parts = {plate(0, 1, false), plate(1, 8, twoSided)};
    return model;
}

TextureImage image(std::initializer_list<int> values)
{
    TextureImage result;
    result.width = std::uint32_t(values.size() / 4);
    result.height = 1;
    for (const int value : values)
        result.pixels.push_back(std::byte(value));
    return result;
}

} // namespace

TEST_CASE("Only a lamp's cover gives light, not its pole")
{
    const auto lights = lampLightsOf(lamp());
    REQUIRE(lights.size() == 1);
    REQUIRE(lights[0].texture == Cover);
    REQUIRE(lights[0].area == Approx(2));
}

TEST_CASE("A lamp's light starts in front of the middle of its cover")
{
    const auto lights = lampLightsOf(lamp());
    REQUIRE(lights.size() == 1);
    REQUIRE(lights[0].position[0] == Approx(1));
    REQUIRE(lights[0].position[1] < 8);
    REQUIRE(lights[0].position[1] > 7);
    REQUIRE(lights[0].position[2] == Approx(0.5));
}

TEST_CASE("A cover that faces all around has its light in the middle")
{
    const auto lights = lampLightsOf(lamp(true));
    REQUIRE(lights.size() == 1);
    REQUIRE(lights[0].position[1] == Approx(8));
}

TEST_CASE("A cover without a surface gives no light")
{
    Model model = lamp();
    model.parts[1].corners = {0, 0, 0};
    REQUIRE(lampLightsOf(model).empty());
}

TEST_CASE("A lamp's colour is that of the bright parts of its cover")
{
    const auto colour = lampColour(image({255, 204, 102, 255, 20, 10, 5, 255}));
    REQUIRE(colour[0] == Approx(1));
    REQUIRE(colour[1] == Approx(0.8));
    REQUIRE(colour[2] == Approx(0.4));
}

TEST_CASE("A cover without bright parts gives white light")
{
    REQUIRE(lampColour(image({20, 10, 5, 255})) == std::array<float, 3>{1, 1, 1});
    REQUIRE(lampColour({}) == std::array<float, 3>{1, 1, 1});
}

// SPDX-License-Identifier: GPL-3.0-only
#include "imported_data.h"

#include <catch2/catch_test_macros.hpp>

using namespace neweden;

namespace {

PlayfieldGround smallGround()
{
    PlayfieldGround ground;
    ground.cellsAcross = 1;
    ground.cellsDown = 2;
    ground.cellSize = 4;
    ground.gridWidth = 3;
    ground.gridHeight = 4;
    for (int i = 0; i < 12; ++i)
        ground.heights.push_back(float(i) / 3);
    ground.tiles = {0, 1, 1u << PlayfieldGround::TurnShift, 0, 1, 0};
    ground.tileTextures = {700, 701};
    return ground;
}

Model sign()
{
    Model model;
    Model::Material &glass = model.materials.emplace_back();
    glass.opacity = 0.5f;
    glass.blend = Model::Blend::Alpha;
    glass.twoSided = true;
    glass.textures = {6190, 3};
    Model::Material &leaves = model.materials.emplace_back();
    leaves.cutoff = 128;
    leaves.hidesWhatIsBehind = false;
    leaves.alphaIsLight = true;
    leaves.rustyPipe = true;
    Model::Part &part = model.parts.emplace_back();
    part.number = 7;
    part.material = 1;
    part.vertices = {{{1, 2, 3}, {0, 1, 0}, {0.25f, 0.5f}}, {{4, 5, 6}, {}, {}}, {}};
    part.corners = {0, 1, 2, 2, 1, 0};
    part.isSeparate = true;
    part.isOneSided = true;
    model.parts.emplace_back(); // an empty one still counts, as swapped textures go by number
    return model;
}

// Every shorter piece of it is refused, and so is anything more.
template<typename Unpack>
void checkDamaged(const std::vector<std::byte> &packed, const Unpack &unpack)
{
    REQUIRE(unpack(packed));
    for (std::size_t size = 0; size < packed.size(); ++size) {
        CAPTURE(size);
        CHECK_FALSE(unpack(std::span(packed).first(size)));
    }
    std::vector<std::byte> changed = packed;
    changed.push_back({});
    CHECK_FALSE(unpack(changed));
    changed = packed;
    changed[0] = std::byte(0xff); // another version
    CHECK_FALSE(unpack(changed));
}

} // namespace

TEST_CASE("The ground comes back as it was packed")
{
    const PlayfieldGround ground = smallGround();
    const auto result = unpackGround(packGround(ground));
    REQUIRE(result);
    CHECK(result->cellsAcross == ground.cellsAcross);
    CHECK(result->cellsDown == ground.cellsDown);
    CHECK(result->cellSize == ground.cellSize);
    CHECK(result->gridWidth == ground.gridWidth);
    CHECK(result->gridHeight == ground.gridHeight);
    CHECK(result->heights == ground.heights);
    CHECK(result->tiles == ground.tiles);
    CHECK(result->tileTextures == ground.tileTextures);
}

TEST_CASE("Water comes back as it was packed")
{
    CHECK(unpackWater(packWater({}))->empty());
    const std::vector<WaterTriangle> water{{StillLiquid::Lava, {{{1, 2, 3}, {4, 5, 6}, {7, 8, 9}}}},
                                           {StillLiquid::Plain, {}}};
    const auto result = unpackWater(packWater(water));
    REQUIRE(result);
    REQUIRE(result->size() == water.size());
    for (std::size_t i = 0; i < water.size(); ++i) {
        CHECK((*result)[i].type == water[i].type);
        CHECK((*result)[i].corners == water[i].corners);
    }
}

TEST_CASE("A model's shape comes back as it was packed")
{
    const Model model = sign();
    const auto result = unpackShape(packShape(model));
    REQUIRE(result);
    REQUIRE(result->materials.size() == model.materials.size());
    for (std::size_t i = 0; i < model.materials.size(); ++i) {
        const Model::Material &was = model.materials[i];
        const Model::Material &is = result->materials[i];
        CHECK(is.opacity == was.opacity);
        CHECK(is.blend == was.blend);
        CHECK(is.cutoff == was.cutoff);
        CHECK(is.twoSided == was.twoSided);
        CHECK(is.hidesWhatIsBehind == was.hidesWhatIsBehind);
        CHECK(is.alphaIsLight == was.alphaIsLight);
        CHECK(is.rustyPipe == was.rustyPipe);
        CHECK(is.textures == was.textures);
    }
    REQUIRE(result->parts.size() == model.parts.size());
    for (std::size_t i = 0; i < model.parts.size(); ++i) {
        const Model::Part &was = model.parts[i];
        const Model::Part &is = result->parts[i];
        CHECK(is.number == was.number);
        CHECK(is.material == was.material);
        CHECK(is.isSeparate == was.isSeparate);
        CHECK(is.isOneSided == was.isOneSided);
        CHECK(is.corners == was.corners);
        REQUIRE(is.vertices.size() == was.vertices.size());
        for (std::size_t v = 0; v < was.vertices.size(); ++v) {
            CHECK(is.vertices[v].position == was.vertices[v].position);
            CHECK(is.vertices[v].texturePlace == was.vertices[v].texturePlace);
        }
    }
}

TEST_CASE("Damaged imported data is refused")
{
    checkDamaged(packGround(smallGround()), unpackGround);
    checkDamaged(packWater(std::vector<WaterTriangle>(2)), unpackWater);
    checkDamaged(packShape(sign()), unpackShape);

    PlayfieldGround ground = smallGround();
    ground.tiles[3] = 2; // no such texture
    CHECK_FALSE(unpackGround(packGround(ground)));
    ground = smallGround();
    ground.heights.pop_back();
    CHECK_FALSE(unpackGround(packGround(ground)));
    Model model = sign();
    model.parts[0].corners[4] = 3; // no such vertex
    CHECK_FALSE(unpackShape(packShape(model)));
}

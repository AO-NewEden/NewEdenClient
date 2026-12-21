// SPDX-License-Identifier: GPL-3.0-only
// Uses small ground records made here, never files from the game.
#include "playfield_ground.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <zlib.h>

#include <bit>
#include <cstdint>
#include <string>
#include <vector>

using namespace neweden;

namespace {

constexpr int Patch = 4;
constexpr int PatchesAcross = 3; // so that the width's largest power of two is the patch size
constexpr int PatchesDown = 1;
constexpr int Width = Patch * PatchesAcross + 1;
constexpr int Height = Patch * PatchesDown + 1;

std::string little(std::uint32_t value, int bytes = 4)
{
    std::string text;
    for (int i = 0; i < bytes; ++i)
        text += char(value >> (8 * i));
    return text;
}

std::string pack(const std::string &data)
{
    uLongf size = compressBound(uLong(data.size()));
    std::string packed(size, '\0');
    REQUIRE(compress(reinterpret_cast<Bytef *>(packed.data()), &size,
                     reinterpret_cast<const Bytef *>(data.data()), uLong(data.size()))
            == Z_OK);
    packed.resize(size);
    return packed;
}

std::string element(const std::string &data)
{
    return little(std::uint32_t(data.size())) + data;
}

std::string field(int key, int type, int elementSize, const std::string &data)
{
    return char(key) + little(type) + little(elementSize) + element(data);
}

struct TestGround
{
    bool wide = false;
    bool tileTypes = true;
    int width = Width;
    std::uint16_t lastTile = 0x4001; // texture 1, turned once
    std::string extraHeights; // added to the first patch before it is packed

    // A height that differs in every row and column, and falls as well as rises.
    int height(int column, int row) const
    {
        const int value = (column * 37 + row * 91 + column * row * 5) % 251;
        return wide ? value * 200 : value;
    }

    std::string record() const
    {
        std::string heights, small, tiles;
        const int bytes = wide ? 2 : 1;
        for (int p = 0; p < PatchesAcross * PatchesDown; ++p) {
            const int left = p % PatchesAcross * Patch;
            const int top = p / PatchesAcross * Patch;
            const auto at = [&](int c, int r) {
                return c < 0 || r < 0 ? 0 : height(left + c, top + r);
            };
            std::string patchHeights, patchTiles;
            for (int r = 0; r <= Patch; ++r) {
                for (int c = 0; c <= Patch; ++c)
                    patchHeights += little(std::uint32_t(at(c, r) - at(c - 1, r) - at(c, r - 1)
                                                         + at(c - 1, r - 1)),
                                           bytes);
            }
            if (p == 0)
                patchHeights += extraHeights;
            for (int i = 0; i < Patch * Patch; ++i)
                patchTiles += little(i == Patch * Patch - 1 ? lastTile : 0, 2);
            heights += element(pack(patchHeights));
            small += element(std::string(wide ? 8 : 4, '\0'));
            tiles += element(pack(patchTiles));
        }

        const std::string contents = little(1) + little(Width - 2, 2) + little(Height - 1, 2)
                + little(std::bit_cast<std::uint32_t>(4.0f))
                + little(std::bit_cast<std::uint32_t>(0.5f)) // height step
                + little(2, 2) + little(249, 2) + little(330, 2) // tile textures
                + "archive names" + field(4, 3, 4, little(std::uint32_t(width)))
                + field(5, 3, 4, little(Height)) + field(8, 9, 1, heights) + field(9, 9, 1, small)
                + field(10, 9, 2, tiles)
                + field(21, 9, 2, element(tileTypes ? little(0, 2) + little(0, 2) : ""));
        return little(RecordType::Ground) + little(790) + little(1) // the record's own header
                + "CHGA" + little(std::uint32_t(contents.size() + 8)) + contents;
    }
};

std::optional<PlayfieldGround> read(const std::string &record, std::string &error)
{
    return readPlayfieldGround(std::as_bytes(std::span(record)), error);
}

} // namespace

TEST_CASE("Ground heights and tiles are unpacked")
{
    TestGround test;
    test.wide = GENERATE(false, true);

    std::string error;
    const auto ground = read(test.record(), error);
    INFO(error);
    REQUIRE(ground);
    CHECK(ground->cellsAcross == Width - 2);
    CHECK(ground->cellsDown == Height - 1);
    CHECK(ground->cellSize == 4.0f);
    REQUIRE(ground->gridWidth == Width);
    REQUIRE(ground->gridHeight == Height);
    CHECK(ground->tileTextures == std::vector<std::uint16_t>{249, 330});

    for (int row = 0; row < Height; ++row) {
        for (int column = 0; column < Width; ++column)
            CHECK(ground->heights[row * Width + column] == test.height(column, row) * 0.5f);
    }

    // The last cell of the second patch.
    const std::uint16_t tile = ground->tiles[(Patch - 1) * (Width - 1) + 2 * Patch - 1];
    CHECK((tile & PlayfieldGround::TileMask) == 1);
    CHECK(tile >> PlayfieldGround::TurnShift == 1);
}

TEST_CASE("Tiles in records without tile types have shorter numbers")
{
    TestGround test;
    test.lastTile = 0x4501;
    test.tileTypes = false;

    std::string error;
    const auto ground = read(test.record(), error);
    INFO(error);
    REQUIRE(ground);
    CHECK(ground->tiles.back() == 0x4001);

    test.tileTypes = true;
    CHECK_FALSE(read(test.record(), error));
}

TEST_CASE("A ground texture's image is found with and without a name before it")
{
    const std::string header(12, '\0');
    const std::string image = GENERATE("\x89PNG image", "\xff\xd8 image");
    const std::string name = GENERATE(std::string(), std::string(24, 'n'));
    const std::string record = header + name + image;

    std::string error;
    const auto found = findGroundImage(std::as_bytes(std::span(record)), error);
    INFO(error);
    REQUIRE(found);
    CHECK(std::string(reinterpret_cast<const char *>(found->data()), found->size()) == image);
}

TEST_CASE("A ground texture without an image is refused")
{
    const std::string record = GENERATE(std::string(), std::string(12, '\0'),
                                        std::string(12, '\0') + '\xff',
                                        std::string(12, '\0') + "\x89PN", std::string(100, 'x'));
    std::string error;
    CHECK_FALSE(findGroundImage(std::as_bytes(std::span(record)), error));
    CHECK_FALSE(error.empty());
}

TEST_CASE("A damaged ground record is refused")
{
    TestGround test;
    std::string record;

    SECTION("a grid far larger than the data")
    {
        test.width = 0x10000;
        record = test.record();
    }
    SECTION("a patch that unpacks to too much")
    {
        test.extraHeights = std::string(100000, 'x');
        record = test.record();
    }
    SECTION("a tile without a texture")
    {
        test.lastTile = 2;
        record = test.record();
    }
    SECTION("unknown format")
    {
        record = test.record();
        record.replace(12, 4, "GNDA");
    }

    std::string error;
    CHECK_FALSE(read(record, error));
    CHECK_FALSE(error.empty());
}

TEST_CASE("A ground record cut off anywhere is refused")
{
    const std::string record = TestGround().record();
    for (std::size_t size = 0; size < record.size(); ++size) {
        std::string error;
        CHECK_FALSE(read(record.substr(0, size), error));
        CHECK_FALSE(error.empty());
    }
}

TEST_CASE("The ground's height is that of the triangles it is drawn with")
{
    PlayfieldGround ground;
    ground.cellsAcross = 1;
    ground.cellsDown = 1;
    ground.cellSize = 4;
    ground.gridWidth = 2;
    ground.gridHeight = 2;
    ground.heights = {0, 4, 4, 20}; // south-west, south-east, north-west, north-east
    CHECK(groundHeightAt(ground, 0, 0) == 0);
    CHECK(groundHeightAt(ground, 4, 0) == 4);
    CHECK(groundHeightAt(ground, 0, 4) == 4);
    CHECK(groundHeightAt(ground, 4, 4) == 20);
    CHECK(groundHeightAt(ground, 2, 2) == 4); // on the split, not halfway to the high corner
    CHECK(groundHeightAt(ground, 1, 1) == 2);
    CHECK(groundHeightAt(ground, 3, 3) == 12);
    CHECK(groundHeightAt(ground, -9, 90) == 4); // taken to the nearest edge
}

TEST_CASE("Cooled lava is found in the cells that show it, however they are turned")
{
    PlayfieldGround ground;
    ground.tileTextures = {1, 476};
    ground.tiles = {0, 1, 0x4000, 0xc001};
    const std::vector<std::uint8_t> shares = findCooledLava(ground);
    REQUIRE(shares.size() == ground.tiles.size());
    CHECK(shares[0] == 0);
    CHECK(shares[1] > 0);
    CHECK(shares[2] == 0);
    CHECK(shares[3] == shares[1]);

    ground.tiles = {0, 0x4000};
    CHECK(findCooledLava(ground).empty());
}

TEST_CASE("Playfield names end at the first zero")
{
    std::string record(20, '\x01');
    record += "Old Athen";
    record.resize(60, '\0');

    std::string error;
    CHECK(readPlayfieldName(std::as_bytes(std::span(record)), error) == "Old Athen");
    CHECK_FALSE(readPlayfieldName(std::as_bytes(std::span(record)).first(40), error));
}

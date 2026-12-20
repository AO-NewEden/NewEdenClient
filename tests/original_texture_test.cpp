// SPDX-License-Identifier: GPL-3.0-only
#include "original_texture.h"
#include "playfield_ground.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

using namespace neweden;

namespace {

// A BMP file of one half transparent pixel.
std::string makeImage()
{
    std::string file = "BM";
    const auto put = [&file](std::uint32_t value, int size) {
        for (int i = 0; i < size; ++i)
            file += char(value >> (8 * i));
    };
    for (const std::uint32_t value : {126u, 0u, 122u, 108u, 1u, 1u})
        put(value, 4);
    put(1, 2);
    put(32, 2);
    for (const std::uint32_t value : {3u, 4u, 0u, 0u, 0u, 0u})
        put(value, 4);
    for (const std::uint32_t mask : {0xff0000u, 0xff00u, 0xffu, 0xff000000u})
        put(mask, 4);
    file += std::string(52, '\0'); // colour space
    put(0x80c86432, 4); // alpha, red, green, blue
    return file;
}

std::span<const std::byte> bytes(const std::string &text)
{
    return std::as_bytes(std::span(text));
}

int alpha(const TextureImage &image)
{
    return std::to_integer<int>(image.pixels.at(3));
}

} // namespace

TEST_CASE("An object texture's image follows the record's header")
{
    const std::string record = std::string(12, '\0') + makeImage();
    std::string error;
    const auto file = findTextureImage(RecordType::ObjectTexture, bytes(record), error);
    REQUIRE(file);
    const auto image = readTextureImage(RecordType::ObjectTexture, *file, error);
    INFO(error);
    REQUIRE(image);
    CHECK((image->width == 1 && image->height == 1));
    CHECK(std::to_integer<int>(image->pixels[0]) == 200);
    CHECK(alpha(*image) == 128);
}

TEST_CASE("Ground textures are never transparent")
{
    const std::string file = makeImage();
    std::string error;
    const auto image = readTextureImage(RecordType::GroundTexture, bytes(file), error);
    REQUIRE(image);
    CHECK(std::to_integer<int>(image->pixels[0]) == 200);
    CHECK(alpha(*image) == 255);
}

TEST_CASE("A texture record without an image is refused")
{
    for (const std::uint32_t type : {RecordType::ObjectTexture, RecordType::GroundTexture}) {
        std::string error;
        CHECK_FALSE(findTextureImage(type, {}, error));
        CHECK_FALSE(error.empty());
        error.clear();
        CHECK_FALSE(findTextureImage(type, bytes(std::string(12, '\0')), error));
        CHECK_FALSE(error.empty());
    }
}

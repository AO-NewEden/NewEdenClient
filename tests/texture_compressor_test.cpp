// SPDX-License-Identifier: GPL-3.0-only
#include "texture_compressor.h"

#include <bc7decomp.h>
#include <rgbcx.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <future>

using namespace neweden;

namespace {

struct Picture
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::byte> pixels;
};

int channel(const Picture &picture, std::uint32_t x, std::uint32_t y, std::uint32_t index)
{
    return std::to_integer<int>(
            picture.pixels.at((std::size_t(y) * picture.width + x) * 4 + index));
}

// Every channel runs in its own direction, so that swapped channels or blocks show up.
Picture gradients(std::uint32_t width, std::uint32_t height, bool transparent = false)
{
    Picture picture{width, height, {}};
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            picture.pixels.push_back(std::byte(40 + x * 2));
            picture.pixels.push_back(std::byte(200 - y * 2));
            picture.pixels.push_back(std::byte(60 + x + y));
            picture.pixels.push_back(std::byte(transparent ? 250 - x - y : 255));
        }
    }
    return picture;
}

Picture unpack(const std::vector<std::byte> &blocks, std::uint32_t width, std::uint32_t height,
               BlockFormat format)
{
    Picture picture{width, height, std::vector<std::byte>(std::size_t(width) * height * 4)};
    const std::byte *block = blocks.data();
    for (std::uint32_t top = 0; top < height; top += 4) {
        for (std::uint32_t left = 0; left < width; left += 4) {
            unsigned char pixels[16 * 4] = {};
            switch (format) {
            case BlockFormat::Bc4:
                rgbcx::unpack_bc4(block, pixels);
                break;
            case BlockFormat::Bc5:
                rgbcx::unpack_bc5(block, pixels);
                break;
            case BlockFormat::Bc7:
                REQUIRE(bc7decomp::unpack_bc7(
                        block, reinterpret_cast<bc7decomp::color_rgba *>(pixels)));
                break;
            }
            block += blockSize(format);
            for (std::uint32_t y = 0; y < std::min(4u, height - top); ++y) {
                for (std::uint32_t x = 0; x < std::min(4u, width - left); ++x) {
                    const std::size_t target = (std::size_t(top + y) * width + left + x) * 4;
                    std::memcpy(&picture.pixels[target], &pixels[(y * 4 + x) * 4], 4);
                }
            }
        }
    }
    return picture;
}

// The largest difference of one value, over the first channels of every pixel.
int largestError(const Picture &picture, TextureUse use, std::uint32_t channels)
{
    const auto blocks = compressTexture(picture.pixels, picture.width, picture.height, use);
    const std::size_t across = (picture.width + 3) / 4;
    const std::size_t down = (picture.height + 3) / 4;
    REQUIRE(blocks.size() == across * down * blockSize(blockFormat(use)));

    const Picture result = unpack(blocks, picture.width, picture.height, blockFormat(use));
    int error = 0;
    for (std::uint32_t y = 0; y < picture.height; ++y) {
        for (std::uint32_t x = 0; x < picture.width; ++x) {
            for (std::uint32_t i = 0; i < channels; ++i)
                error = std::max(error,
                                 std::abs(channel(picture, x, y, i) - channel(result, x, y, i)));
        }
    }
    return error;
}

} // namespace

TEST_CASE("Compressed textures look like their source")
{
    const Picture picture = gradients(64, 32);
    CHECK(largestError(picture, TextureUse::Color, 4) <= 8);
    CHECK(largestError(picture, TextureUse::PackedValues, 4) <= 8);
    CHECK(largestError(picture, TextureUse::NormalMap, 2) <= 2);
    CHECK(largestError(picture, TextureUse::HeightMap, 1) <= 2);
}

TEST_CASE("Compressed textures keep their transparency")
{
    CHECK(largestError(gradients(64, 32, true), TextureUse::Color, 4) <= 8);
}

TEST_CASE("Textures of any size can be compressed")
{
    for (const auto [width, height] : {std::pair(1u, 1u), {2u, 1u}, {5u, 3u}, {7u, 16u}}) {
        CAPTURE(width, height);
        CHECK(largestError(gradients(width, height), TextureUse::Color, 4) <= 8);
        CHECK(largestError(gradients(width, height), TextureUse::HeightMap, 1) <= 2);
    }
}

TEST_CASE("Pixels that don't match the texture's size are refused")
{
    const Picture picture = gradients(8, 8);
    const std::span<const std::byte> pixels = picture.pixels;
    CHECK(compressTexture(pixels, 0, 8, TextureUse::Color).empty());
    CHECK(compressTexture(pixels, 8, 0, TextureUse::Color).empty());
    CHECK(compressTexture(pixels, 8, 9, TextureUse::Color).empty());
    CHECK(compressTexture(pixels, 0xffffffff, 0xffffffff, TextureUse::Color).empty());
    CHECK(compressTexture(pixels.first(pixels.size() - 1), 8, 8, TextureUse::Color).empty());
    CHECK(compressTexture({}, 8, 8, TextureUse::Color).empty());
}

TEST_CASE("Several threads can compress at once")
{
    const Picture picture = gradients(64, 64);
    const auto compress = [&picture] {
        return compressTexture(picture.pixels, picture.width, picture.height, TextureUse::Color);
    };
    std::vector<std::future<std::vector<std::byte>>> results;
    for (int i = 0; i < 8; ++i)
        results.push_back(std::async(std::launch::async, compress));
    const auto expected = compress();
    for (auto &result : results)
        CHECK(result.get() == expected);
}

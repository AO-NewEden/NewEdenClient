// SPDX-License-Identifier: GPL-3.0-only
#include "dds_file.h"
#include "little_endian.h"

#include <bc7decomp.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>

using namespace neweden;

namespace {

using Color = std::array<int, 4>;

TextureImage draw(std::uint32_t width, std::uint32_t height,
                  const std::function<Color(std::uint32_t, std::uint32_t)> &color)
{
    TextureImage image{width, height, {}};
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            for (const int value : color(x, y))
                image.pixels.push_back(std::byte(value));
        }
    }
    return image;
}

TextureImage fill(std::uint32_t width, std::uint32_t height, const Color &color)
{
    return draw(width, height, [&color](auto, auto) { return color; });
}

Color at(const TextureImage &image, std::uint32_t x, std::uint32_t y)
{
    Color color;
    for (std::size_t i = 0; i < color.size(); ++i)
        color[i] = std::to_integer<int>(
                image.pixels.at((std::size_t(y) * image.width + x) * 4 + i));
    return color;
}

double solidShare(const TextureImage &image, int cutoff)
{
    int solid = 0;
    for (std::uint32_t y = 0; y < image.height; ++y) {
        for (std::uint32_t x = 0; x < image.width; ++x)
            solid += at(image, x, y)[3] >= cutoff;
    }
    return double(solid) / (double(image.width) * image.height);
}

} // namespace

TEST_CASE("Mipmaps halve a texture down to one pixel")
{
    // Grey, which the working space leaves as it is.
    const auto mipmaps = makeMipmaps(fill(16, 4, {20, 20, 20, 255}), TextureUse::Color);
    REQUIRE(mipmaps.size() == 5);
    CHECK((mipmaps[1].width == 8 && mipmaps[1].height == 2));
    CHECK((mipmaps[3].width == 2 && mipmaps[3].height == 1));
    CHECK((mipmaps[4].width == 1 && mipmaps[4].height == 1));
    for (const TextureImage &mipmap : mipmaps)
        CHECK(at(mipmap, mipmap.width - 1, mipmap.height - 1) == Color{20, 20, 20, 255});
}

TEST_CASE("Colours are averaged as light, other values as they are")
{
    const TextureImage image = draw(4, 4, [](std::uint32_t x, std::uint32_t y) {
        const int value = (x + y) % 2 ? 255 : 0;
        return Color{value, value, value, 255};
    });
    CHECK(at(makeMipmaps(image, TextureUse::Color).back(), 0, 0)[0] == 188);
    CHECK(at(makeMipmaps(image, TextureUse::PackedValues).back(), 0, 0)[0] == 128);
}

TEST_CASE("Transparent pixels don't tint their neighbours")
{
    const TextureImage image = draw(8, 8, [](std::uint32_t x, std::uint32_t) {
        return x % 2 ? Color{200, 200, 200, 255} : Color{255, 0, 255, 0};
    });
    const auto mipmaps = makeMipmaps(image, TextureUse::Color);
    CHECK(at(mipmaps[1], 0, 0) == Color{200, 200, 200, 128});
    CHECK(at(mipmaps.back(), 0, 0) == Color{200, 200, 200, 128});
}

TEST_CASE("Textures with holes stay equally solid at every size")
{
    // Thin slanted bars, which plain averaging makes vanish.
    const TextureImage bars = draw(64, 64, [](std::uint32_t x, std::uint32_t y) {
        const double place = x * 0.137 + y * 0.071;
        return Color{80, 80, 80, place - std::floor(place) < 0.25 ? 255 : 0};
    });
    const int cutoff = 160;
    const double share = solidShare(bars, cutoff);
    REQUIRE(solidShare(makeMipmaps(bars, TextureUse::Color)[3], cutoff) == 0);

    const auto mipmaps = makeMipmaps(bars, TextureUse::Color, cutoff);
    CHECK(mipmaps.front().pixels == bars.pixels);
    for (std::size_t i = 1; i <= 3; ++i) {
        CAPTURE(i);
        CHECK(std::abs(solidShare(mipmaps[i], cutoff) - share) < 0.05);
    }
}

TEST_CASE("Textures without any solid pixels stay empty")
{
    const auto mipmaps = makeMipmaps(fill(8, 8, {9, 9, 9, 0}), TextureUse::Color, 128);
    for (const TextureImage &mipmap : mipmaps)
        CHECK(at(mipmap, 0, 0)[3] == 0);
}

TEST_CASE("Normals stay one unit long")
{
    const TextureImage image = draw(4, 4, [](std::uint32_t x, std::uint32_t) {
        return x % 2 ? Color{218, 128, 218, 255} : Color{128, 218, 218, 255};
    });
    const Color normal = at(makeMipmaps(image, TextureUse::NormalMap).back(), 0, 0);
    const double length = std::hypot(normal[0] / 127.5 - 1, normal[1] / 127.5 - 1,
                                     normal[2] / 127.5 - 1);
    CHECK(std::abs(length - 1) < 0.02);
    CHECK(std::abs(normal[0] - normal[1]) <= 1);
    CHECK(normal[0] > 160);
}

TEST_CASE("Sides that aren't a multiple of 4 are stretched")
{
    const TextureImage image = draw(9, 3, [](std::uint32_t x, std::uint32_t) {
        return Color{int(x) * 20, 100, 100, 255};
    });
    const auto mipmaps = makeMipmaps(image, TextureUse::PackedValues);
    REQUIRE(mipmaps.size() == 4);
    CHECK((mipmaps[0].width == 12 && mipmaps[0].height == 4));
    CHECK(at(mipmaps[0], 0, 0)[0] == 0);
    CHECK(at(mipmaps[0], 11, 3)[0] == 160);
    CHECK(std::abs(at(mipmaps.back(), 0, 0)[0] - 80) <= 2);
}

TEST_CASE("Textures that don't match their size have no mipmaps")
{
    TextureImage image = fill(8, 8, {1, 2, 3, 4});
    image.pixels.pop_back();
    CHECK(makeMipmaps(image, TextureUse::Color).empty());
    CHECK(makeMipmaps({}, TextureUse::Color).empty());
    CHECK(makeMipmaps({0xffffffff, 0xffffffff, {}}, TextureUse::Color).empty());
    CHECK(makeMipmaps({1u << 20, 1, std::vector<std::byte>(4u << 20)}, TextureUse::Color).empty());
}

TEST_CASE("DDS files hold every mipmap behind their header")
{
    const auto mipmaps = makeMipmaps(fill(16, 8, {200, 100, 50, 255}), TextureUse::PackedValues);
    const auto file = makeDds(mipmaps, TextureUse::PackedValues);
    REQUIRE(file.size() == 148 + (8 + 2 + 1 + 1 + 1) * 16);

    CHECK(little32(file, 0) == 0x20534444);
    CHECK(little32(file, 4) == 124);
    CHECK(little32(file, 12) == 8); // height
    CHECK(little32(file, 16) == 16); // width
    CHECK(little32(file, 20) == 8 * 16); // bytes of the first mipmap
    CHECK(little32(file, 28) == 5); // mipmaps
    CHECK(little32(file, 76) == 32);
    CHECK(little32(file, 84) == 0x30315844);
    CHECK(little32(file, 128) == 98);

    for (std::size_t block = 148; block < file.size(); block += 16) {
        bc7decomp::color_rgba pixels[16];
        REQUIRE(bc7decomp::unpack_bc7(&file[block], pixels));
        CHECK(std::abs(pixels[0].r - 200) <= 2);
        CHECK(std::abs(pixels[0].g - 100) <= 2);
        CHECK(std::abs(pixels[0].b - 50) <= 2);
        CHECK(int(pixels[0].a) >= 254); // the encoder may give up one step for better colours
    }
}

TEST_CASE("DDS files name the format for each use")
{
    const TextureImage image = fill(4, 4, {128, 128, 255, 255});
    for (const auto [use, format, size] :
         {std::tuple(TextureUse::Color, 99u, 16u), {TextureUse::PackedValues, 98u, 16u},
          {TextureUse::NormalMap, 83u, 16u}, {TextureUse::HeightMap, 80u, 8u}}) {
        CAPTURE(format);
        const auto file = makeDds(makeMipmaps(image, use), use);
        REQUIRE(file.size() == 148 + 3 * size);
        CHECK(little32(file, 128) == format);
    }
}

TEST_CASE("A texture array holds its layers one behind the other")
{
    const auto red = makeDds(makeMipmaps(fill(8, 4, {200, 0, 0, 255}), TextureUse::Color),
                             TextureUse::Color);
    const auto blue = makeDds(makeMipmaps(fill(8, 4, {0, 0, 200, 255}), TextureUse::Color),
                              TextureUse::Color);
    const std::size_t header = 148;
    const std::vector<std::span<const std::byte>> layers{std::span(red).subspan(header),
                                                         std::span(blue).subspan(header)};
    const auto file = makeDdsArray(8, 4, 4, layers, TextureUse::Color);
    REQUIRE(file.size() == header + layers[0].size() + layers[1].size());
    CHECK(little32(file, 140) == 2); // layers
    // Otherwise it has the header of a single one.
    for (std::size_t place = 0; place < header; place += 4) {
        CAPTURE(place);
        CHECK((place == 140 || little32(file, place) == little32(red, place)));
    }
    CHECK(std::ranges::equal(std::span(file).subspan(header, layers[0].size()), layers[0]));
    CHECK(std::ranges::equal(std::span(file).subspan(header + layers[0].size()), layers[1]));
}

TEST_CASE("Layers of different lengths make no texture array")
{
    const std::vector<std::byte> bytes(32);
    const std::vector<std::span<const std::byte>> layers{bytes, std::span(bytes).first(16)};
    CHECK(makeDdsArray(4, 4, 1, layers, TextureUse::Color).empty());
    CHECK(makeDdsArray(4, 4, 1, {}, TextureUse::Color).empty());
}

TEST_CASE("Incomplete mipmaps make no DDS file")
{
    auto mipmaps = makeMipmaps(fill(8, 8, {1, 2, 3, 255}), TextureUse::Color);
    CHECK(makeDds({}, TextureUse::Color).empty());
    CHECK(makeDds(std::span(mipmaps).first(2), TextureUse::Color).empty());
    CHECK(makeDds(std::span(mipmaps).subspan(2), TextureUse::Color).empty());
    mipmaps[1].pixels.clear();
    CHECK(makeDds(mipmaps, TextureUse::Color).empty());
}

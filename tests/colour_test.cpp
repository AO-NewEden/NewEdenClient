// SPDX-License-Identifier: GPL-3.0-only
#include "colour.h"
#include "mipmaps.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdlib>

using namespace neweden;

namespace {

float toLight(float value)
{
    return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
}

int fromLight(float value)
{
    const float encoded = value <= 0.0031308f ? value * 12.92f
                                              : 1.055f * std::pow(value, 1 / 2.4f) - 0.055f;
    return int(std::lround(std::clamp(encoded, 0.0f, 1.0f) * 255));
}

TextureImage fill(std::uint32_t side, const std::array<int, 4> &pixel)
{
    TextureImage image{side, side, {}};
    for (std::uint32_t i = 0; i < side * side; ++i) {
        for (const int value : pixel)
            image.pixels.push_back(std::byte(value));
    }
    return image;
}

} // namespace

TEST_CASE("Greys keep their brightness in the working space")
{
    for (const float grey : {0.0f, 0.01f, 0.18f, 0.5f, 1.0f, 4.0f}) {
        CAPTURE(grey);
        for (const float value : toWorkingColour({grey, grey, grey}))
            CHECK(std::abs(value - grey) <= 1e-5f * std::max(1.0f, grey));
    }
}

TEST_CASE("The working space's two matrices undo each other")
{
    for (std::size_t row = 0; row < 3; ++row) {
        for (std::size_t column = 0; column < 3; ++column) {
            float sum = 0;
            for (std::size_t i = 0; i < 3; ++i)
                sum += ToWorkingColour[row][i] * FromWorkingColour[i][column];
            CAPTURE(row, column);
            CHECK(std::abs(sum - (row == column ? 1.0f : 0.0f)) < 1e-5f);
        }
    }
}

TEST_CASE("sRGB colours are inside the working space")
{
    for (const auto &row : ToWorkingColour) {
        for (const float value : row)
            CHECK(value >= 0);
    }
}

TEST_CASE("Colour textures are stored in the working space")
{
    for (const std::array<int, 4> pixel :
         {std::array{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255}, {200, 120, 40, 90}}) {
        CAPTURE(pixel[0], pixel[1], pixel[2]);
        const std::array<float, 3> expected = toWorkingColour(
                {toLight(float(pixel[0]) / 255), toLight(float(pixel[1]) / 255),
                 toLight(float(pixel[2]) / 255)});
        for (const TextureImage &level : makeMipmaps(fill(8, pixel), TextureUse::Color)) {
            CAPTURE(level.width);
            for (std::size_t i = 0; i < 3; ++i)
                CHECK(std::abs(std::to_integer<int>(level.pixels[i]) - fromLight(expected[i])) <= 1);
            CHECK(std::to_integer<int>(level.pixels[3]) == pixel[3]);
        }
    }
}

TEST_CASE("Textures that aren't colours keep their values")
{
    const TextureImage image = fill(8, {200, 120, 40, 90});
    for (const TextureUse use : {TextureUse::PackedValues, TextureUse::HeightMap}) {
        for (const TextureImage &level : makeMipmaps(image, use)) {
            for (std::size_t i = 0; i < 4; ++i)
                CHECK(level.pixels[i] == image.pixels[i]);
        }
    }
}

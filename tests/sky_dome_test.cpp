// SPDX-License-Identifier: GPL-3.0-only
// Uses a small dome made here, never one from the game.
#include "sky_dome.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <vector>

using namespace neweden;

namespace {

constexpr std::uint32_t Width = 40;
constexpr std::uint32_t Height = 20;

// Four pixels with colours of their own: 1 to 4 times 50.
const TextureImage Picture = [] {
    TextureImage image{2, 2, {}};
    for (int i = 1; i <= 4; ++i) {
        for (int channel = 0; channel < 4; ++channel)
            image.pixels.push_back(std::byte(50 * i));
    }
    return image;
}();

// A pyramid over the viewer. Its sides stand in the north, east, south and west, and each shows the
// middle of one pixel. Like the game's domes it lies on its side: up is towards -z, and north
// towards +y.
const Model::Part Dome = [] {
    Model::Part part;
    const std::array<std::array<float, 3>, 4> feet{
            {{-10, 10, 0}, {10, 10, 0}, {10, -10, 0}, {-10, -10, 0}}};
    const std::array<std::array<float, 2>, 4> places{
            {{0.25f, 0.25f}, {0.75f, 0.25f}, {0.25f, 0.75f}, {0.75f, 0.75f}}};
    for (std::size_t side = 0; side < 4; ++side) {
        for (const auto &position : {feet[side], feet[(side + 1) % 4], {0, 0, -10}}) {
            part.corners.push_back(std::uint16_t(part.vertices.size()));
            part.vertices.push_back({position, {}, places[side]});
        }
    }
    return part;
}();

std::vector<std::byte> paint(std::uint32_t row)
{
    std::vector<std::byte> pixels(Width * 3, std::byte(7));
    SkyPainter(Dome, Picture, Width, Height).paintRow(row, pixels);
    return pixels;
}

} // namespace

TEST_CASE("The sky's map goes clockwise around from north")
{
    const std::vector<std::byte> pixels = paint(12); // about a third of the way up
    CHECK(pixels[1 * 3] == std::byte(50));
    CHECK(pixels[11 * 3] == std::byte(100));
    CHECK(pixels[21 * 3] == std::byte(150));
    CHECK(pixels[31 * 3] == std::byte(200));
}

TEST_CASE("The sky's map has no holes above the dome's edge, and nothing below it")
{
    for (std::uint32_t row = 0; row < Height; ++row) {
        const float up = 90 - (float(row) + 0.5f) / Height * (90 - SkyPainter::Lowest);
        for (const std::byte pixel : paint(row)) {
            if (up > 1)
                CHECK(pixel != std::byte(0));
            if (up < -1)
                CHECK(pixel == std::byte(0));
        }
    }
}

TEST_CASE("A dome or picture that is empty leaves the sky black")
{
    std::vector<std::byte> pixels(Width * 3, std::byte(7));
    SkyPainter({}, Picture, Width, Height).paintRow(3, pixels);
    CHECK(pixels == std::vector<std::byte>(Width * 3));
}

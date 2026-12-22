// SPDX-License-Identifier: GPL-3.0-only
#include "sky_dome.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace neweden {

namespace {

using Vector = std::array<float, 3>;

constexpr float Degree = std::numbers::pi_v<float> / 180;
constexpr float Haze = SkyPainter::Haze;

Vector cross(const Vector &a, const Vector &b)
{
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

float dot(const Vector &a, const Vector &b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

Vector minus(const Vector &a, const Vector &b)
{
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

} // namespace

SkyPainter::SkyPainter(const Model::Part &dome, const TextureImage &picture, std::uint32_t width,
                       std::uint32_t height)
    : m_dome(dome), m_picture(picture), m_width(width), m_height(height)
{
}

bool SkyPainter::meets(std::size_t triangle, const Vector &direction,
                       std::array<float, 2> &place) const
{
    const auto corner = [&](std::size_t i) -> const Model::Vertex & {
        return m_dome.vertices[m_dome.corners[triangle * 3 + i]];
    };
    const Vector &a = corner(0).position;
    const Vector toB = minus(corner(1).position, a);
    const Vector toC = minus(corner(2).position, a);
    const Vector across = cross(direction, toC);
    const float turn = dot(toB, across);
    if (std::abs(turn) < 1e-6f)
        return false;
    constexpr float Edge = 1e-4f; // nothing may fall between two triangles
    const Vector fromA{-a[0], -a[1], -a[2]};
    const float b = dot(fromA, across) / turn;
    const Vector along = cross(fromA, toB);
    const float c = dot(direction, along) / turn;
    if (b < -Edge || c < -Edge || b + c > 1 + Edge || dot(toC, along) / turn <= 0)
        return false;
    for (std::size_t axis = 0; axis < 2; ++axis)
        place[axis] = corner(0).texturePlace[axis] * (1 - b - c) + corner(1).texturePlace[axis] * b
                + corner(2).texturePlace[axis] * c;
    return true;
}

Vector SkyPainter::colourAt(const std::array<float, 2> &place) const
{
    // The picture repeats beyond its edges.
    const float x = place[0] * float(m_picture.width) - 0.5f;
    const float y = place[1] * float(m_picture.height) - 0.5f;
    const float left = std::floor(x);
    const float top = std::floor(y);
    const auto wrap = [](float at, std::uint32_t size) {
        const auto rest = std::int64_t(at) % std::int64_t(size);
        return std::size_t(rest < 0 ? rest + std::int64_t(size) : rest);
    };
    const auto channel = [&](float column, float row, std::size_t i) {
        const std::size_t pixel = wrap(row, m_picture.height) * m_picture.width
                + wrap(column, m_picture.width);
        return float(std::to_integer<int>(m_picture.pixels[pixel * 4 + i]));
    };
    Vector colour;
    for (std::size_t i = 0; i < 3; ++i)
        colour[i] = std::lerp(
                std::lerp(channel(left, top, i), channel(left + 1, top, i), x - left),
                std::lerp(channel(left, top + 1, i), channel(left + 1, top + 1, i), x - left),
                y - top);
    return colour;
}

void SkyPainter::paintRow(std::uint32_t row, std::span<std::byte> pixels) const
{
    std::ranges::fill(pixels, std::byte(0));
    const std::size_t triangles = m_dome.corners.size() / 3;
    if (triangles == 0 || m_picture.pixels.empty())
        return;
    const float up = 90 - (float(row) + 0.5f) / float(m_height) * (90 - Lowest);
    std::size_t last = 0; // the next pixel is mostly in the same triangle
    for (std::uint32_t column = 0; column < m_width; ++column) {
        const float turn = (float(column) + 0.5f) / float(m_width) * 360 * Degree;
        const float level = std::cos(up * Degree);
        // The models of the sky lie on their side: their up is towards their own -z.
        const Vector direction{std::sin(turn) * level, std::cos(turn) * level,
                               -std::sin(up * Degree)};
        std::array<float, 2> place{};
        bool found = meets(last, direction, place);
        for (std::size_t i = 0; i < triangles && !found; ++i) {
            found = meets(i, direction, place);
            if (found)
                last = i;
        }
        if (!found)
            continue;
        const Vector colour = colourAt(place);
        for (std::size_t i = 0; i < 3; ++i) {
            const float kept = std::max(colour[i] - Haze, 0.0f) * 255 / (255 - Haze);
            pixels[std::size_t(column) * 3 + i] = std::byte(std::lround(kept));
        }
    }
}

} // namespace neweden

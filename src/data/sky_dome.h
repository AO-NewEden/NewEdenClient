// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "mipmaps.h"
#include "model.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace neweden {

// Models that the original game draws around the camera for Rubi-Ka's night. Its files call them
// nebulas_sphere.abiff and moonmesh_large, _small and _medium.abiff.
namespace SkyModel {
constexpr std::uint32_t Stars = 204162; // with two galaxies
constexpr std::uint32_t LargeMoon = 3161; // all three show the same picture
constexpr std::uint32_t SmallMoon = 17304;
constexpr std::uint32_t MediumMoon = 17303;
} // namespace SkyModel

// Unrolls a dome with a picture on it into a map of the sky, which can be mirrored and doesn't need
// the dome any more.
//
// Columns go clockwise all the way around, from north. Rows go from straight up down to Lowest.
class SkyPainter
{
public:
    static constexpr float Lowest = -12; // degrees above the horizon
    // Of 255. The picture's galaxies fade out in a faint glow, and the dome's triangles take pieces
    // of it all over the sky, where they show as patches with straight edges. What is no brighter
    // is black, and brighter colours are stretched to keep their top.
    static constexpr float Haze = 8;

    // Both are used later, so keep them.
    SkyPainter(const Model::Part &dome, const TextureImage &picture, std::uint32_t width,
               std::uint32_t height);

    // Three bytes for each pixel, red first. Black where the dome has nothing. Safe to call from
    // several threads.
    void paintRow(std::uint32_t row, std::span<std::byte> pixels) const;

private:
    // Whether a direction meets the triangle, and at which place in the picture.
    bool meets(std::size_t triangle, const std::array<float, 3> &direction,
               std::array<float, 2> &place) const;
    std::array<float, 3> colourAt(const std::array<float, 2> &place) const;

    const Model::Part &m_dome;
    const TextureImage &m_picture;
    const std::uint32_t m_width;
    const std::uint32_t m_height;
};

} // namespace neweden

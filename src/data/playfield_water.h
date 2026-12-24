// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace neweden {

// Some of the types of a WaterTriangle that lie still.
namespace StillLiquid {
constexpr std::uint32_t Plain = 0; // the sea too
constexpr std::uint32_t Lava = 2;
constexpr std::uint32_t Swamp = 4;
constexpr std::uint32_t Toxic = 6;
constexpr std::uint32_t Brown = 8;
constexpr std::uint32_t BlueGreen = 10;
constexpr std::uint32_t ExitMarker = 16; // no liquid: marks where players leave the playfield
} // namespace StillLiquid

// A piece of a liquid's surface, in the same coordinates as the ground.
struct WaterTriangle
{
    // Odd types fall, like a waterfall; the even type below each one is the same liquid lying still.
    std::uint32_t type = 0;
    std::array<std::array<float, 3>, 3> corners{}; // x, height, z
};

// Takes the contents of an outdoor playfield's Playfield record. Returns nothing and sets error if
// it's damaged, and an empty list if the playfield is dry.
std::optional<std::vector<WaterTriangle>> readPlayfieldWater(std::span<const std::byte> record,
                                                             std::string &error);

// The height of the still liquid at a place, the highest if there are several. It may lie below the
// ground there. Nothing if there is none.
std::optional<float> stillLevelAt(std::span<const WaterTriangle> water, float x, float z);

// How far a place is from the triangle across the map, in metres. 0 above or below it.
float distanceTo(const WaterTriangle &triangle, float x, float z);

// Which triangles make up a fall: those of the same falling type that share a corner have the same
// number, the index of one of them. Still ones have their own index.
//
// Some falls wrap around a cliff. Alike splits those into parts that run about the same way: it's
// the least cosine of the angle between two neighbours in one part.
std::vector<std::size_t> findFalls(std::span<const WaterTriangle> water, float alike = -1);

// Which way each triangle's liquid runs downhill across the map: x and z, of length 1. The triangles
// of a fall, as findFalls() numbers them, run the same way. Zero for still liquids, and where a fall
// has no way, such as a level one.
std::vector<std::array<float, 2>> flowDirections(std::span<const WaterTriangle> water,
                                                 std::span<const std::size_t> falls);

// The way up from a piece of a surface: its length is twice the area, and its height never negative.
std::array<float, 3> upwardNormal(const WaterTriangle &triangle);

} // namespace neweden

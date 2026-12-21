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
constexpr std::uint32_t Swamp = 4;
constexpr std::uint32_t Brown = 8;
constexpr std::uint32_t BlueGreen = 10;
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

} // namespace neweden

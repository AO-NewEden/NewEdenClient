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

} // namespace neweden

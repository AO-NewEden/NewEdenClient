// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "placed_objects.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace neweden {

// An object that the original game puts where it doesn't belong.
struct Misplaced
{
    std::uint32_t model = 0;
    std::array<float, 3> position{}; // to about half a metre
};

// Takes the text of a playfield's file in game/changes. Each line takes one object away:
//     remove <model> at <x> <y> <z>
// Empty lines and those that start with # are skipped. Returns nothing and sets error if there is
// anything else.
std::optional<std::vector<Misplaced>> readMisplaced(std::string_view text, std::string &error);

void removeMisplaced(std::span<const Misplaced> misplaced, std::vector<PlacedObject> &objects);

} // namespace neweden

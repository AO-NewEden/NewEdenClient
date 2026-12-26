// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "water_layout.h"

#include <godot_cpp/variant/string.hpp>

#include <cstdint>
#include <optional>

namespace neweden {

// The scene of a playfield that people edit. PlayfieldImporter makes it, and never overwrites it.
godot::String playfieldScene(std::uint32_t playfield);

// The lakes, rivers and waterfalls that are placed in that scene, wherever in it they are, in the
// ground's coordinates. Nothing if there's no such scene; also nothing, with a warning, if it can't
// be opened. Where the playfield isn't imported on this computer, Godot reports its scenery as
// missing, but the water is there.
std::optional<WaterLayout> readPlacedWater(std::uint32_t playfield);

} // namespace neweden

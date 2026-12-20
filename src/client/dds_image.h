// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <godot_cpp/classes/image.hpp>

#include <cstddef>
#include <span>

namespace neweden {

// The contents of a DDS file as a Godot image. Null if Godot can't read it.
godot::Ref<godot::Image> openDds(std::span<const std::byte> file);

// Stands in for textures that can't be used. Easy to spot.
godot::Ref<godot::Image> createPinkImage(godot::Vector2i size);

} // namespace neweden

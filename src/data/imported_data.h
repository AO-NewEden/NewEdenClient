// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "model.h"
#include "playfield_ground.h"
#include "playfield_water.h"

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace neweden {

// What the importer keeps beside the Godot resources it makes, because the client works with it: the
// water needs to know the ground and what stands in it, and snow lies on both. Pack turns something
// into bytes that a resource can hold, and unpack turns them back. Unpack returns nothing if they are
// damaged, or come from an importer that packed them in another way: then import again.

std::vector<std::byte> packGround(const PlayfieldGround &ground);
std::optional<PlayfieldGround> unpackGround(std::span<const std::byte> packed);

std::vector<std::byte> packWater(std::span<const WaterTriangle> water);
std::optional<std::vector<WaterTriangle>> unpackWater(std::span<const std::byte> packed);

// Only a model's shape, and what its materials let through: no normals, no colours, and no names.
std::vector<std::byte> packShape(const Model &model);
std::optional<Model> unpackShape(std::span<const std::byte> packed);

} // namespace neweden

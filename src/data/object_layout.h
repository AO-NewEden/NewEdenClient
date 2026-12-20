// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "placed_objects.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace neweden {

// Where a placed object's model ends up, in the game's coordinates: a point p of the model is drawn
// at axes[0] * p.x + axes[1] * p.y + axes[2] * p.z + origin.
struct Placement
{
    std::array<std::array<float, 3>, 3> axes{};
    std::array<float, 3> origin{};

    std::array<float, 3> apply(const std::array<float, 3> &point) const;
};

Placement placementOf(const PlacedObject &object);

struct Model;

// A model where an object puts it.
struct PlacedModel
{
    const Model *model = nullptr;
    Placement placement;
};

// Objects that look the same, with the same model and the same swapped textures, and stand in the
// same square of the playfield. They can be drawn together.
struct ObjectGroup
{
    std::uint32_t model = 0;
    std::vector<PlacedObject::TextureSwap> textures;
    std::int32_t column = 0; // of the square, counted from x = 0 in steps of its side
    std::int32_t row = 0; // the same along z
    std::vector<std::size_t> objects; // indexes into the list that was grouped
};

// Every object goes into exactly one group, in squares with the given side, in metres. Groups come in
// a fixed order, and so do the objects in each.
std::vector<ObjectGroup> groupObjects(const std::vector<PlacedObject> &objects, float side);

} // namespace neweden

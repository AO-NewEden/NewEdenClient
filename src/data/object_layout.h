// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "biome.h"
#include "placed_objects.h"
#include "playfield_water.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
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
struct SeaMap;

// A model where an object puts it.
struct PlacedModel
{
    const Model *model = nullptr;
    Placement placement;
};

// Notes which objects have to be drawn before the water: those that are seen through it, such as
// plants in a pond, and those it may mirror, such as palms around a dark oasis. Things that only
// lie on the water, such as mist, don't count. Objects whose model isn't listed are left alone.
void markObjectsAtWater(std::span<PlacedObject> objects,
                        const std::map<std::uint32_t, Model> &models,
                        std::span<const WaterTriangle> water, Biome biome, const SeaMap &sea);

// Objects that look the same, with the same model and the same swapped textures, and stand in the
// same square of the playfield, with the same beforeWater. They can be drawn together.
struct ObjectGroup
{
    std::uint32_t model = 0;
    std::vector<PlacedObject::TextureSwap> textures;
    PlacedObject::BeforeWater beforeWater = PlacedObject::BeforeWater::No;
    std::int32_t column = 0; // of the square, counted from x = 0 in steps of its side
    std::int32_t row = 0; // the same along z
    std::vector<std::size_t> objects; // indexes into the list that was grouped
};

// Every object goes into exactly one group, in squares with the given side, in metres. Groups come in
// a fixed order, and so do the objects in each.
std::vector<ObjectGroup> groupObjects(const std::vector<PlacedObject> &objects, float side);

// The column or row of the large square that a small one lies in, when a large square is count
// small ones wide.
std::int32_t largeSquare(std::int32_t small, std::int32_t count);

// Whether the low-detail model can be drawn in place of the full one, far away: it has fewer
// triangles, and fills about the same space.
bool canStandIn(const Model &low, const Model &full);

} // namespace neweden

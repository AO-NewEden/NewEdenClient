// SPDX-License-Identifier: GPL-3.0-only
#include "object_layout.h"

#include "model.h"
#include "sea_map.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <numbers>
#include <set>

using namespace neweden;
using Catch::Approx;

namespace {

// A quarter turn around the y axis.
const std::array<float, 4> QuarterTurn{0, std::sin(std::numbers::pi_v<float> / 4), 0,
                                       std::cos(std::numbers::pi_v<float> / 4)};

void requireNear(const std::array<float, 3> &actual, const std::array<float, 3> &expected)
{
    for (std::size_t i = 0; i < 3; ++i)
        REQUIRE(actual[i] == Approx(expected[i]).margin(1e-5));
}

PlacedObject objectAt(float x, float z, std::uint32_t model = 1)
{
    PlacedObject object;
    object.model = model;
    object.position = {x, 5, z};
    return object;
}

} // namespace

TEST_CASE("The model's middle lands on the object's position")
{
    PlacedObject object = objectAt(10, 20);
    object.rotation = QuarterTurn;
    object.scale = 3;
    object.stretch = 2;
    object.shear = 0.5f;
    requireNear(placementOf(object).apply({0, 0, 0}), {10, 5, 20});
}

TEST_CASE("Scale and turn keep the model's shape")
{
    PlacedObject object = objectAt(0, 0);
    object.rotation = {0.1f, 0.7f, -0.3f, 0.6f}; // not quite unit length
    object.scale = 2;
    const Placement placement = placementOf(object);
    for (std::size_t a = 0; a < 3; ++a) {
        for (std::size_t b = 0; b < 3; ++b) {
            float dot = 0;
            for (std::size_t i = 0; i < 3; ++i)
                dot += placement.axes[a][i] * placement.axes[b][i];
            REQUIRE(dot == Approx(a == b ? 4.0f : 0.0f).margin(1e-5));
        }
    }
}

TEST_CASE("A turn around y turns the model's x towards its -z")
{
    PlacedObject object = objectAt(0, 0);
    object.rotation = QuarterTurn;
    requireNear(placementOf(object).apply({1, 0, 0}), {0, 5, -1});
    requireNear(placementOf(object).apply({0, 1, 0}), {0, 6, 0});
}

TEST_CASE("Stretch and shear only change the model along its x")
{
    PlacedObject object = objectAt(0, 0);
    object.scale = 2;
    object.stretch = 1.5f;
    object.shear = 0.25f;
    const Placement placement = placementOf(object);
    // Stretched to 1.5, rising 0.25 for each stretched unit, then all doubled.
    requireNear(placement.apply({1, 0, 0}), {3, 5.75f, 0});
    requireNear(placement.apply({0, 1, 0}), {0, 7, 0});
    requireNear(placement.apply({0, 0, 1}), {0, 5, 2});
}

TEST_CASE("Every object is in the large square around its small one")
{
    std::vector<PlacedObject> objects;
    for (const float x : {-1300.0f, -512.0f, -511.0f, -1.0f, 0.0f, 127.0f, 512.0f, 2000.0f}) {
        for (const float z : {-600.0f, 5.0f, 511.0f, 513.0f})
            objects.push_back(objectAt(x, z));
    }
    std::vector<std::pair<std::int32_t, std::int32_t>> large(objects.size());
    for (const ObjectGroup &group : groupObjects(objects, 512)) {
        for (const std::size_t i : group.objects)
            large[i] = {group.column, group.row};
    }
    for (const ObjectGroup &group : groupObjects(objects, 128)) {
        for (const std::size_t i : group.objects)
            CHECK(large[i] == std::pair(largeSquare(group.column, 4), largeSquare(group.row, 4)));
    }
}

TEST_CASE("Only a simpler model of about the same size stands in for another")
{
    // Triangles from one corner of a box to the opposite one.
    const auto make = [](float size, std::size_t triangles) {
        Model model;
        Model::Part &part = model.parts.emplace_back();
        part.vertices.resize(3);
        part.vertices[1].position = {size, 0, 0};
        part.vertices[2].position = {size, size, size};
        for (std::size_t i = 0; i < triangles; ++i)
            part.corners.insert(part.corners.end(), {0, 1, 2});
        return model;
    };
    const Model full = make(10, 100);
    CHECK(canStandIn(make(10, 20), full));
    CHECK(canStandIn(make(9.5f, 20), full));
    CHECK_FALSE(canStandIn(make(5, 20), full));
    CHECK_FALSE(canStandIn(make(20, 20), full));
    CHECK_FALSE(canStandIn(make(10, 100), full));
    CHECK_FALSE(canStandIn(Model(), full));
}

TEST_CASE("Objects in still water, or around water that mirrors them, are drawn before it")
{
    Model plant;
    plant.parts.emplace_back().vertices.resize(2);
    plant.parts[0].vertices[1].position = {0, 3, 0};
    const std::map<std::uint32_t, Model> models{{1, plant}};

    // They stand at height 5. The first is under a pond, the second beside it.
    std::vector<PlacedObject> objects{objectAt(2, 2), objectAt(20, 2)};
    const auto pondAt = [](float level, std::uint32_t type) {
        return std::vector<WaterTriangle>{{type, {{{0, level, 0}, {0, level, 8}, {8, level, 0}}}}};
    };
    const auto isInWater = [&](const std::vector<WaterTriangle> &water) {
        for (PlacedObject &object : objects)
            object.beforeWater = PlacedObject::BeforeWater::No;
        markObjectsAtWater(objects, models, water, Biome::Green, SeaMap());
        CHECK(objects[1].beforeWater == PlacedObject::BeforeWater::No);
        return objects[0].beforeWater == PlacedObject::BeforeWater::Only;
    };
    const std::uint32_t mud = StillLiquid::Brown; // it mirrors nothing here
    CHECK(isInWater(pondAt(20, mud))); // right under the surface
    CHECK(isInWater(pondAt(7, mud))); // its top stands out
    CHECK_FALSE(isInWater(pondAt(5.1f, mud))); // it lies on the water
    CHECK_FALSE(isInWater(pondAt(4, mud)));
    CHECK_FALSE(isInWater(pondAt(20, mud + 1))); // a fall

    REQUIRE(isInWater(pondAt(20, mud)));
    objects.push_back(objectAt(2, 2)); // the same, but dry
    CHECK(groupObjects(objects, 128).size() == 2);

    // Swamp water mirrors what is around it, but not what is far away.
    for (const Biome biome : {Biome::Green, Biome::Desert, Biome::Swamp}) {
        objects = {objectAt(2, 2), objectAt(20, 2), objectAt(500, 2)};
        markObjectsAtWater(objects, models, pondAt(4, StillLiquid::Swamp), biome, SeaMap());
        CHECK(objects[0].beforeWater == PlacedObject::BeforeWater::Only);
        CHECK(objects[1].beforeWater == PlacedObject::BeforeWater::Only);
        CHECK(objects[2].beforeWater == PlacedObject::BeforeWater::No);
    }

    // Around these, leaves stay soft, but not where they are seen through the water.
    for (const std::uint32_t type : {StillLiquid::BlueGreen, StillLiquid::Plain}) {
        objects = {objectAt(2, 2), objectAt(20, 2)};
        markObjectsAtWater(objects, models, pondAt(20, type), Biome::Desert, SeaMap());
        CHECK(objects[0].beforeWater == PlacedObject::BeforeWater::Only);
        CHECK(objects[1].beforeWater == PlacedObject::BeforeWater::Also);
    }

    // The sea is plain water too, but it mirrors nothing.
    SeaMap sea;
    sea.width = sea.height = 1;
    sea.cellSize = 4;
    sea.points.resize(1);
    sea.points[0].distance = -10; // land, 10 metres from the shore
    objects = {objectAt(20, 2)};
    markObjectsAtWater(objects, models, pondAt(4, StillLiquid::Plain), Biome::Desert, sea);
    CHECK(objects[0].beforeWater == PlacedObject::BeforeWater::No);
}

TEST_CASE("Every object is in exactly one group of objects that look the same")
{
    std::vector<PlacedObject> objects{objectAt(1, 1), objectAt(2, 3), objectAt(-1, 1),
                                      objectAt(1, 1, 2), objectAt(130, 1), objectAt(1, 1)};
    objects[5].textures = {{0, 7}};

    const std::vector<ObjectGroup> groups = groupObjects(objects, 128);
    std::multiset<std::size_t> seen;
    for (const ObjectGroup &group : groups) {
        REQUIRE_FALSE(group.objects.empty());
        for (const std::size_t i : group.objects) {
            seen.insert(i);
            const PlacedObject &object = objects[i];
            REQUIRE(object.model == group.model);
            REQUIRE(object.textures.size() == group.textures.size());
            for (std::size_t s = 0; s < group.textures.size(); ++s) {
                REQUIRE(object.textures[s].part == group.textures[s].part);
                REQUIRE(object.textures[s].texture == group.textures[s].texture);
            }
            REQUIRE(std::floor(object.position[0] / 128) == float(group.column));
            REQUIRE(std::floor(object.position[2] / 128) == float(group.row));
        }
    }
    REQUIRE(seen == std::multiset<std::size_t>{0, 1, 2, 3, 4, 5});
    // Only the first two share everything.
    REQUIRE(groups.size() == objects.size() - 1);
}

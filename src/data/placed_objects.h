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

// An object that stands in a playfield: a building, a tree, a lamp. The original calls them statels.
//
// Its model is first stretched and sheared, then scaled, turned and moved to its position. Like
// everything in the game's coordinates, y is up and z counts towards the north.
struct PlacedObject
{
    struct TextureSwap
    {
        std::uint32_t part = 0; // of the model
        std::uint32_t texture = 0; // id of an ObjectTexture record
    };

    std::uint32_t model = 0; // id of a Model record
    std::array<float, 3> position{};
    std::array<float, 4> rotation{0, 0, 0, 1}; // a quaternion: x, y, z, w
    float scale = 1;
    float stretch = 1; // along the model's x only
    float shear = 0; // how far the stretched model rises for each unit of x
    std::uint32_t color = 0xffffff;
    std::vector<TextureSwap> textures; // used in place of the model's own
    // Whether its leaves are drawn before the water, instead of blended with what is behind them,
    // or both. Not in the file, see markObjectsAtWater().
    enum class BeforeWater { No, Only, Also } beforeWater = BeforeWater::No;
};

struct PlacedLight
{
    enum class Kind { Directional = 1, Point = 2, Spot = 4 };

    std::uint8_t kind = 0; // a Kind, or one we don't know
    std::array<float, 3> position{};
    std::array<float, 4> rotation{0, 0, 0, 1};
    std::array<std::uint8_t, 3> color{};
    float range = 0; // metres; for points and spots, like the rest
    std::array<float, 3> falloff{}; // divides the light by a + b * distance + c * distance^2
    float innerAngle = 0; // degrees, only for spots
    float outerAngle = 0;
};

struct PlacedObjects
{
    std::vector<PlacedObject> objects;
    std::vector<PlacedLight> lights;
};

// Takes the contents of an outdoor playfield's file, cd_image/data/statels/<playfield>.pf. Returns
// nothing and sets error if it's damaged. Indoor playfields have another layout, which isn't read.
std::optional<PlacedObjects> readPlacedObjects(std::span<const std::byte> file,
                                               std::string &error);

} // namespace neweden

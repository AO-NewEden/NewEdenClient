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

// The shape of a placed object, in the original game's coordinates: y is up and z counts towards the
// north. Animated models are in their first pose.
struct Model
{
    struct Vertex
    {
        std::array<float, 3> position{};
        std::array<float, 3> normal{};
        std::array<float, 2> texturePlace{};
    };

    enum class Blend {
        None,
        Alpha, // mixed with what is behind, by its alpha
        Add, // added to what is behind, such as glows
    };

    struct Material
    {
        std::string name;
        std::array<float, 3> diffuse{1, 1, 1};
        std::array<float, 3> specular{};
        std::array<float, 3> emissive{};
        float opacity = 1;
        std::vector<std::uint32_t> textures; // ids of ObjectTexture records
        Blend blend = Blend::None;
        std::uint8_t cutoff = 0; // pixels with less alpha aren't drawn
        bool twoSided = false;
        bool hidesWhatIsBehind = true; // it writes depth
        bool alphaIsLight = false; // the texture's alpha says where it glows, not what is solid
        bool rustyPipe = false; // drawn as our own rusted steel. Not in the file, see separatePipes().
    };

    // Triangles with the same material.
    struct Part
    {
        std::string name;
        std::uint32_t number = 0; // as PlacedObject::TextureSwap counts them
        std::size_t material = 0;
        std::vector<Vertex> vertices;
        std::vector<std::uint16_t> corners; // three for each triangle, anticlockwise from the front
        // Not in the file: see PartChange.
        bool isSeparate = false; // drawn as a mesh of its own
        bool isOneSided = false; // drawn from the front of its triangles only
    };

    std::vector<Material> materials;
    std::vector<Part> parts;
};

// Takes a Model or LowDetailModel record. Returns nothing and sets error if it's damaged.
std::optional<Model> readModel(std::span<const std::byte> record, std::string &error);

// Whether an ObjectTexture shows lava, or lava beside rock. Some streams of lava are models with a
// picture of it, instead of a liquid.
bool showsLava(std::uint32_t texture);

} // namespace neweden

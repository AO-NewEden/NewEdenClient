// SPDX-License-Identifier: GPL-3.0-only
#include "liquid_surface.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader_material.hpp>

#include <cstring>
#include <optional>

namespace neweden {

namespace {

constexpr std::uint32_t FirstLava = 2;

// The original game's colours. Alpha is how hard the liquid is to see through. Falling liquids have
// the odd numbers, and look like the still one below them.
std::optional<godot::Color> liquidColour(std::uint32_t type)
{
    switch (type & ~1u) {
    case FirstLava:
        return godot::Color::hex(0xff0000ff);
    case 4:
        return godot::Color::hex(0x1f3a21f2); // dark green
    case 6:
        return godot::Color::hex(0x27fc05f7); // toxic
    case 8:
        return godot::Color::hex(0x663b1bed); // brown
    case 10:
        return godot::Color::hex(0x33997f99); // blue green
    case 12:
        return godot::Color::hex(0xc8e6ffcc); // pale blue
    case 14:
        return godot::Color::hex(0xffffffff);
    case 16:
        return std::nullopt; // only marks where players leave the playfield
    case 18:
        return godot::Color::hex(0x349dfa33); // clear blue
    default:
        return godot::Color::hex(0x00186acc); // water
    }
}

enum class Water { None, Clean, Swamp, Brown, Scum }; // as in liquid.gdshader

Water waterKind(std::uint32_t type, Biome biome)
{
    switch (type & ~1u) {
    case 0:
    case 12:
    case 18:
        return Water::Clean;
    case 10:
        return biome == Biome::Desert ? Water::Scum : Water::Clean;
    case 4:
        return Water::Swamp;
    case 8:
        return biome == Biome::Desert ? Water::Brown : Water::None; // elsewhere it's mud
    default:
        return Water::None; // toxic waste, mud, lava and the like
    }
}

// How a kind of still water looks in a playfield.
struct LakeLook
{
    godot::Color shallow;
    godot::Color middle;
    godot::Color deep;
    godot::Color deepest;
    float clear; // metres that let about a third of the light through
};

LakeLook lakeLook(Biome biome, Water water)
{
    if (biome == Biome::Desert && water == Water::Swamp) // a dark and murky oasis
        return {{0.17f, 0.24f, 0.17f}, {0.11f, 0.24f, 0.21f}, {0.08f, 0.20f, 0.20f},
                {0.06f, 0.16f, 0.18f}, 0.4f};
    if (biome == Biome::Desert && water == Water::Brown) // a shallow one: grey green, clear edge
        return {{0.20f, 0.28f, 0.24f}, {0.08f, 0.14f, 0.13f}, {0.06f, 0.11f, 0.11f},
                {0.05f, 0.09f, 0.09f}, 0.7f};
    if (biome == Biome::Desert && water == Water::Scum) // dark teal, under mats of algae
        return {{0.15f, 0.21f, 0.12f}, {0.05f, 0.18f, 0.15f}, {0.03f, 0.17f, 0.16f},
                {0.02f, 0.14f, 0.14f}, 0.7f};
    if (biome == Biome::Desert) // a big lake: deep teal almost to its shore
        return {{0.07f, 0.32f, 0.29f}, {0.03f, 0.29f, 0.28f}, {0.01f, 0.26f, 0.26f},
                {0.01f, 0.22f, 0.23f}, 0.15f};
    if (biome == Biome::Swamp || water == Water::Swamp) // murky, from olive to almost black
        return {{0.27f, 0.27f, 0.13f}, {0.17f, 0.19f, 0.09f}, {0.10f, 0.12f, 0.06f},
                {0.06f, 0.08f, 0.04f}, 0.35f};
    return {{0.20f, 0.36f, 0.24f}, {0.09f, 0.27f, 0.22f}, {0.04f, 0.18f, 0.18f},
            {0.02f, 0.11f, 0.13f}, 0.9f}; // a forest lake: dark green
}

void setLakeLooks(godot::ShaderMaterial &material, Biome biome)
{
    godot::PackedColorArray shallow, middle, deep, deepest;
    godot::PackedFloat32Array clear;
    for (const Water water : {Water::Clean, Water::Swamp, Water::Brown, Water::Scum}) {
        const LakeLook look = lakeLook(biome, water);
        shallow.push_back(look.shallow);
        middle.push_back(look.middle);
        deep.push_back(look.deep);
        deepest.push_back(look.deepest);
        clear.push_back(look.clear);
    }
    material.set_shader_parameter("lake_shallow", shallow);
    material.set_shader_parameter("lake_middle", middle);
    material.set_shader_parameter("lake_deep", deep);
    material.set_shader_parameter("lake_deepest", deepest);
    material.set_shader_parameter("lake_clear", clear);
}

godot::Ref<godot::Texture2D> createHeights(const PlayfieldGround &ground)
{
    godot::PackedByteArray bytes;
    bytes.resize(std::int64_t(ground.heights.size() * sizeof(float)));
    std::memcpy(bytes.ptrw(), ground.heights.data(), std::size_t(bytes.size()));
    return godot::ImageTexture::create_from_image(godot::Image::create_from_data(
            std::int32_t(ground.gridWidth), std::int32_t(ground.gridHeight), false,
            godot::Image::FORMAT_RF, bytes));
}

} // namespace

void LiquidSurface::_bind_methods()
{
}

bool LiquidSurface::load(std::span<const WaterTriangle> water, const PlayfieldGround &ground,
                         Biome biome, const godot::Ref<godot::Texture2D> &seaMap,
                         std::string &error)
{
    set_mesh({});

    godot::PackedVector3Array positions;
    godot::PackedVector3Array normals;
    godot::PackedColorArray colours;
    godot::PackedVector2Array looks;
    godot::PackedVector2Array kinds;
    for (const WaterTriangle &triangle : water) {
        const auto colour = liquidColour(triangle.type);
        if (!colour)
            continue;

        godot::Vector3 corners[3];
        for (int i = 0; i < 3; ++i) {
            const auto &[x, height, z] = triangle.corners[i];
            corners[i] = {x, height, -z}; // see PlayfieldTerrain
        }
        godot::Vector3 normal = (corners[1] - corners[0]).cross(corners[2] - corners[0]);
        if (normal.is_zero_approx())
            continue;
        normal.normalize();
        if (normal.y < 0)
            normal = -normal;
        // The sea is made of panels that tilt a little, which would show as patches of light.
        if (!(triangle.type & 1))
            normal = godot::Vector3(0, 1, 0);

        const float glow = (triangle.type & ~1u) == FirstLava ? 1 : 0;
        const float maybeSea = triangle.type == 0 ? 1 : 0;
        const auto kind = float(waterKind(triangle.type, biome));
        const float still = triangle.type & 1 ? 0 : mirrorsLand(biome, triangle.type) ? 2 : 1;
        for (const godot::Vector3 &corner : corners) {
            positions.push_back(corner);
            normals.push_back(normal);
            colours.push_back(*colour);
            looks.push_back({glow, maybeSea});
            kinds.push_back({kind, still});
        }
    }
    if (positions.is_empty())
        return true;

    const godot::Ref<godot::ShaderMaterial> original =
            godot::ResourceLoader::get_singleton()->load("res://liquid.tres");
    if (original.is_null()) {
        error = "the liquid material is missing";
        return false;
    }
    const godot::Ref<godot::ShaderMaterial> material = original->duplicate();
    material->set_shader_parameter("has_sea", seaMap.is_valid());
    material->set_shader_parameter("sea_map", seaMap);
    material->set_shader_parameter("cell_size", ground.cellSize);
    material->set_shader_parameter("ground_heights", createHeights(ground));
    setLakeLooks(**material, biome);

    godot::Array arrays;
    arrays.resize(godot::Mesh::ARRAY_MAX);
    arrays[godot::Mesh::ARRAY_VERTEX] = positions;
    arrays[godot::Mesh::ARRAY_NORMAL] = normals;
    arrays[godot::Mesh::ARRAY_COLOR] = colours;
    arrays[godot::Mesh::ARRAY_TEX_UV] = looks;
    arrays[godot::Mesh::ARRAY_TEX_UV2] = kinds;

    godot::Ref<godot::ArrayMesh> mesh;
    mesh.instantiate();
    mesh->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays);
    mesh->surface_set_material(0, material);
    set_mesh(mesh);
    return true;
}

} // namespace neweden

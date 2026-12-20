// SPDX-License-Identifier: GPL-3.0-only
#include "liquid_surface.h"

#include "playfield_ground.h"
#include "playfield_water.h"
#include "resource_database.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/resource_loader.hpp>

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

} // namespace

void LiquidSurface::_bind_methods()
{
}

bool LiquidSurface::load(const ResourceDatabase &database, std::uint32_t playfield,
                         std::string &error)
{
    set_mesh({});
    const auto record = database.read(RecordType::Playfield, playfield, error);
    if (!record)
        return false;
    const auto water = readPlayfieldWater(*record, error);
    if (!water)
        return false;

    godot::PackedVector3Array positions;
    godot::PackedVector3Array normals;
    godot::PackedColorArray colours;
    godot::PackedVector2Array looks;
    for (const WaterTriangle &triangle : *water) {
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
        for (const godot::Vector3 &corner : corners) {
            positions.push_back(corner);
            normals.push_back(normal);
            colours.push_back(*colour);
            looks.push_back({glow, 0});
        }
    }
    if (positions.is_empty())
        return true;

    const godot::Ref<godot::Material> material =
            godot::ResourceLoader::get_singleton()->load("res://liquid.tres");
    if (material.is_null()) {
        error = "the liquid material is missing";
        return false;
    }

    godot::Array arrays;
    arrays.resize(godot::Mesh::ARRAY_MAX);
    arrays[godot::Mesh::ARRAY_VERTEX] = positions;
    arrays[godot::Mesh::ARRAY_NORMAL] = normals;
    arrays[godot::Mesh::ARRAY_COLOR] = colours;
    arrays[godot::Mesh::ARRAY_TEX_UV] = looks;

    godot::Ref<godot::ArrayMesh> mesh;
    mesh.instantiate();
    mesh->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays);
    mesh->surface_set_material(0, material);
    set_mesh(mesh);
    return true;
}

} // namespace neweden

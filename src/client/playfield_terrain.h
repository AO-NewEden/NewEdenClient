// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "playfield_ground.h"

#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/texture2d_array.hpp>

#include <cstdint>
#include <string>

namespace neweden {

class ResourceDatabase;
class TextureCache;

// Draws the ground of an outdoor playfield, with the original tiles.
//
// The game counts z towards the north and Godot counts it towards the south, so game position
// (x, y, z) is at (x, y, -z) here.
class PlayfieldTerrain : public godot::Node3D
{
    GDCLASS(PlayfieldTerrain, godot::Node3D)

public:
    // Replaces the ground. Returns false and sets error if it can't be drawn.
    bool load(const ResourceDatabase &database, const TextureCache &cache, PlayfieldGround ground,
              std::string &error);

    // The middle of the playfield, on the ground.
    godot::Vector3 middle() const;

protected:
    static void _bind_methods();

private:
    float heightAt(std::uint32_t column, std::uint32_t row) const;
    godot::Vector3 normalAt(std::uint32_t column, std::uint32_t row) const;
    godot::Ref<godot::Texture2DArray> loadTiles(const ResourceDatabase &database,
                                                const TextureCache &cache,
                                                std::string &error) const;
    godot::Ref<godot::Material> createMaterial(const godot::Ref<godot::Texture2DArray> &tiles) const;
    godot::Ref<godot::Mesh> createChunk(std::uint32_t firstColumn, std::uint32_t firstRow) const;

    PlayfieldGround m_ground;
};

} // namespace neweden

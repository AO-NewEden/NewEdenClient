// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "ground_tiles.h"
#include "playfield_ground.h"
#include "snow_free.h"

#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/texture2d.hpp>

#include <cstdint>
#include <string>

namespace neweden {

// The map as a texture, for the shaders that draw snow, with a texel for each point. Null if the
// map is empty.
godot::Ref<godot::Texture2D> createSnowTexture(const SnowFreeMap &snow);

// Draws the ground of an outdoor playfield, with the original tiles.
//
// The game counts z towards the north and Godot counts it towards the south, so game position
// (x, y, z) is at (x, y, -z) here.
class PlayfieldTerrain : public godot::Node3D
{
    GDCLASS(PlayfieldTerrain, godot::Node3D)

public:
    // Replaces the ground. Textures has a place for each of its tileTextures. Returns false and sets
    // error if it can't be drawn.
    bool load(PlayfieldGround ground, const GroundTextures &textures, std::string &error);

    // For ground that a scene draws already, with this material.
    void use(PlayfieldGround ground, const godot::Ref<godot::ShaderMaterial> &material);

    // The middle of the playfield, on the ground.
    godot::Vector3 middle() const;

    // Covers the ground with snow, as much as the map from createSnowTexture() allows, and where
    // the sky-depth map shows nothing above it (see SkyDepth). Call it after load() or
    // use().
    void showSnow(const godot::Ref<godot::Texture2D> &snow);

protected:
    static void _bind_methods();

private:
    float heightAt(std::uint32_t column, std::uint32_t row) const;
    godot::Vector3 normalAt(std::uint32_t column, std::uint32_t row) const;
    godot::Ref<godot::ShaderMaterial> createMaterial(const GroundTextures &textures) const;
    godot::Ref<godot::Mesh> createChunk(std::uint32_t firstColumn, std::uint32_t firstRow) const;

    PlayfieldGround m_ground;
    godot::Ref<godot::ShaderMaterial> m_material;
};

} // namespace neweden

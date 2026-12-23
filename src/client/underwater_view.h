// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "liquid_surface.h"
#include "playfield_ground.h"
#include "water_bodies.h"

#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/shader_material.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace neweden {

// What the camera sees from inside a body of water. A body's planes only tell its level: between
// that and the ground all is water, so a camera below the level looks through water, which takes
// the light as the lake's own colour does (game/underwater.gdshader).
class UnderwaterView : public godot::MeshInstance3D
{
    GDCLASS(UnderwaterView, godot::MeshInstance3D)

public:
    // Takes the playfield's bodies of still liquid (findWaterBodies()), and the ground they were
    // found on. Returns false and sets error if its shader is missing.
    bool load(std::span<const WaterBody> bodies, const PlayfieldGround &ground,
              std::uint32_t playfield, std::string &error);

    void _process(double seconds) override;

protected:
    static void _bind_methods() {}

private:
    float m_cell = 1; // metres between the ground's points
    std::uint32_t m_width = 0; // points in a row
    std::uint32_t m_height = 0;
    // For each of the ground's points: which body's liquid lies over it (-1 for none), and that
    // liquid's level there.
    std::vector<std::int32_t> m_bodyAt;
    std::vector<float> m_levelAt;
    std::vector<WaterLook> m_looks; // each body's
    godot::Ref<godot::ShaderMaterial> m_material;
};

} // namespace neweden

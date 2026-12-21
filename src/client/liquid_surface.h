// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "biome.h"
#include "playfield_ground.h"
#include "playfield_water.h"

#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/texture2d.hpp>

#include <span>
#include <string>

namespace neweden {

// Draws the lakes, rivers, lava and other liquids of an outdoor playfield.
class LiquidSurface : public godot::MeshInstance3D
{
    GDCLASS(LiquidSurface, godot::MeshInstance3D)

public:
    // Replaces the liquids, and leaves out what SeaSurface draws. The map is SeaSurface::map(), and
    // the ground tells how deep they are. The biome decides how clean water looks. Returns false
    // and sets error if they can't be drawn.
    bool load(std::span<const WaterTriangle> water, const PlayfieldGround &ground, Biome biome,
              const godot::Ref<godot::Texture2D> &seaMap, std::string &error);

protected:
    static void _bind_methods();

private:
    godot::MultiMeshInstance3D *m_bursts = nullptr; // what the lava's hot spots throw up
};

} // namespace neweden

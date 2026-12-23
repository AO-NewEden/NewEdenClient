// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "playfield_ground.h"
#include "playfield_water.h"
#include "sea_map.h"

#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/texture2d.hpp>

#include <cstdint>
#include <span>
#include <string>

namespace neweden {

// Draws the lakes, rivers, lava and other liquids of an outdoor playfield.
class LiquidSurface : public godot::MeshInstance3D
{
    GDCLASS(LiquidSurface, godot::MeshInstance3D)

public:
    // Replaces the liquids, and leaves out what SeaSurface draws: the sea, and SeaSurface::map() of
    // it. The ground tells how deep they are. The playfield's biome decides how clean water looks,
    // unless plainWaterOf() says otherwise. Frozen turns still water to ice, with snow along its
    // shores (the white Christmas). With simulated falls, FallWater draws the water on falls.
    // Returns false and sets error if they can't be drawn.
    bool load(std::span<const WaterTriangle> original, const PlayfieldGround &ground,
              std::uint32_t playfield, const SeaMap &sea, const godot::Ref<godot::Texture2D> &seaMap,
              bool frozen, bool simulatedFalls, std::string &error);

protected:
    static void _bind_methods();

private:
    // Shows the quads in the node, and makes that if there is none. Null shows nothing. Reach is
    // how many metres they fly at most. Returns false and sets error if the material is missing.
    bool showQuads(godot::MultiMeshInstance3D *&node, const godot::Ref<godot::MultiMesh> &quads,
                   const char *material, float reach, std::string &error);

    godot::MultiMeshInstance3D *m_bursts = nullptr; // what the lava's hot spots throw up
    godot::MultiMeshInstance3D *m_spray = nullptr; // where waterfalls land
    godot::Node3D *m_toxicGlow = nullptr; // lights along the shores of toxic liquid
};

} // namespace neweden

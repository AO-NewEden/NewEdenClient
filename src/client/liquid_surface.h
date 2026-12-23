// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "fall_sheet.h"
#include "playfield_ground.h"
#include "playfield_water.h"
#include "sea_map.h"

#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/color.hpp>

#include <cstdint>
#include <span>
#include <string>

namespace neweden {

// How water of a still type looks in a playfield, as its lakes are drawn: its colour as sRGB, and
// the metres of it that let about a third of the light through.
struct WaterLook
{
    godot::Color colour;
    float clear = 1;
};
WaterLook waterLookOf(std::uint32_t still, std::uint32_t playfield);

// What liquid.gdshader is told about each corner of water of a still type in a playfield: its
// colour (COLOR) and its kind (UV2), as the lakes' corners have them.
struct WaterVertexLook
{
    godot::Color colour;
    godot::Vector2 kind;
};
WaterVertexLook waterVertexLookOf(std::uint32_t still, std::uint32_t playfield);

// Draws the lakes, rivers, lava and other liquids of an outdoor playfield.
class LiquidSurface : public godot::MeshInstance3D
{
    GDCLASS(LiquidSurface, godot::MeshInstance3D)

public:
    // Replaces the liquids, and leaves out what SeaSurface draws: the sea, and SeaSurface::map() of
    // it. The ground tells how deep they are. The playfield's biome decides how clean water looks,
    // unless plainWaterOf() says otherwise. Frozen turns still water to ice, with snow along its
    // shores (the white Christmas). With simulated falls, FallWater draws the water on falls, as
    // sheets (FallWater::sheetFrame()) that the planes are cut around, so that the two are one
    // surface. Returns false and sets error if they can't be drawn.
    bool load(std::span<const WaterTriangle> original, const PlayfieldGround &ground,
              std::uint32_t playfield, const SeaMap &sea, const godot::Ref<godot::Texture2D> &seaMap,
              bool frozen, bool simulatedFalls, std::span<const FallSheetFrame> sheets,
              std::string &error);

    // The material the water's planes are drawn with, for the falls' sheets to be drawn with too;
    // null before load().
    godot::Ref<godot::ShaderMaterial> waterMaterial() const { return m_waterMaterial; }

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
    godot::Ref<godot::ShaderMaterial> m_waterMaterial;
};

} // namespace neweden

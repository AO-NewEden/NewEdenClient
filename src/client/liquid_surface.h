// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "liquid_shape.h"
#include "playfield_ground.h"
#include "playfield_water.h"
#include "sea_map.h"
#include "water_mesh.h"

#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/color.hpp>

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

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

// The picture that every RiverWater draws its water into, for liquid.gdshader (RiverAtlas).
struct RiverPicture
{
    struct Place
    {
        float x = 0; // of the river's first corner, in the game's coordinates
        float z = 0;
        std::uint32_t column = 0; // of that corner in the picture
        std::uint32_t row = 0;
        int coarser = 0; // how many times its cells are doubled from cellSize
    };

    godot::Ref<godot::Texture2D> texture; // null if no river runs
    // Over the same, what stands in the water (RiverGrid::standing); null if nothing does.
    godot::Ref<godot::Texture2D> standing;
    float cellSize = 1; // metres between two of its texels, for the river with the finest cells
    std::vector<Place> places; // of each river's grid

    // What liquid.gdshader is told about a corner of the water (CUSTOM1).
    std::array<float, 4> cornerOf(const WaterMesh::Vertex &vertex) const;
};

// Draws the lakes, rivers, lava and other liquids of an outdoor playfield.
class LiquidSurface : public godot::MeshInstance3D
{
    GDCLASS(LiquidSurface, godot::MeshInstance3D)

public:
    // Replaces the liquids: the lakes and rivers are the mesh, whose rivers have their levels from
    // the picture. FallWater draws the falls, and mist rises at their feet. The game's own planes
    // are only drawn where they are lava. Leaves out what SeaSurface draws: the sea, and
    // SeaSurface::map() of it. The ground tells how deep the liquids are. The playfield's biome
    // decides how clean water looks, unless plainWaterOf() says otherwise. Frozen turns still water
    // to ice, with snow along its shores (the white Christmas). Returns false and sets error if they
    // can't be drawn.
    bool load(const WaterMesh &lakesAndRivers, const RiverPicture &rivers,
              std::span<const FallFoot> feet, std::span<const WaterTriangle> original,
              const PlayfieldGround &ground, std::uint32_t playfield, const SeaMap &sea,
              const godot::Ref<godot::Texture2D> &seaMap, bool frozen, std::string &error);

    // The material the lakes and rivers are drawn with, for the falls' sheets to be drawn with too;
    // null before load(), and if there are none.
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

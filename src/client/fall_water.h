// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "fluid_surface_effect.h"
#include "liquid_surface.h"
#include "playfield_ground.h"
#include "playfield_water.h"

#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/variant/rid.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace godot {
class Light3D;
class ReflectionProbe;
class RenderingDevice;
}

namespace neweden {

struct FallGuide;

// Water that runs down a fall, simulated on the GPU with the Position Based Material Point Method
// (see fall_water_kernels.h) and drawn by surface() from its grid. One for each fall.
class FallWater : public godot::Node3D
{
    GDCLASS(FallWater, godot::Node3D)

public:
    ~FallWater() override;

    // Draws the water, on the camera that shows it; null if there's none.
    godot::Ref<FluidSurfaceEffect> surface() const { return m_surface; }

    // How many falls of water (not lava) the playfield has.
    static std::size_t fallCount(std::span<const WaterTriangle> water, const PlayfieldGround &ground);

    // Simulates the playfield's fall number which, of fallCount(). Count is how many particles
    // carry its water; 0 shows none. Returns false and sets error if it can't run. The water looks
    // like the playfield's lakes.
    bool load(std::span<const WaterTriangle> water, const PlayfieldGround &ground,
              std::uint32_t playfield, std::size_t which, std::uint32_t count, std::string &error);

    // The water mirrors the sky, which is as bright as RubiKaSky::daylight(), and the sun, which
    // shines from its light; null for none.
    void setLight(float daylight, const godot::Light3D *sun);

    // Where its sheet lies on the river's plane, for LiquidSurface to cut the plane around, so
    // that the plane's edge and the sheet's are the same vertices.
    const FallSheetFrame &sheetFrame() const { return m_sheet; }
    // Draws its water as that sheet, with the planes' material (LiquidSurface::waterMaterial()),
    // and no longer by surface()'s ray march, which keeps the mist.
    void drawAsSheet(const godot::Ref<godot::ShaderMaterial> &material);

    void _process(double seconds) override;

protected:
    static void _bind_methods();

private:
    struct Settings; // the kernels' push constant

    void step(double seconds);
    void freeAll();
    // The density map, read back from the GPU on the render thread: hands it to buildSheet() on
    // the main thread.
    void densityRead(const godot::PackedByteArray &bytes);
    void buildSheet(const godot::PackedByteArray &bytes);
    // The water's volume at a place in the game's coordinates, in the map's units (630 full).
    float volumeAt(float x, float y, float z) const;

    godot::RenderingDevice *m_device = nullptr;
    std::vector<godot::RID> m_buffers;
    std::vector<godot::RID> m_shaders; // the pipelines and uniform sets go with them
    std::vector<godot::RID> m_pipelines;
    std::vector<godot::RID> m_sets;
    godot::Ref<FluidSurfaceEffect> m_surface;
    std::uint32_t m_count = 0; // of particles
    std::uint32_t m_frame = 0; // steps so far
    std::uint32_t m_flip = 0; // which of the two grids the particles scattered into last
    float m_cell = 0; // metres between the grid's nodes
    std::array<std::uint32_t, 3> m_gridSize{};
    std::uint32_t m_profileCount = 0;
    std::uint32_t m_widthCount = 0;
    std::array<float, 2> m_way{};
    float m_drainLevel = 0;
    float m_pool = 0; // the level of the pool it falls into
    float m_beyond = 0;
    WaterLook m_look; // of the playfield's lakes
    float m_cellSize = 1;
    std::uint32_t m_gridWidth = 0;
    std::uint32_t m_gridHeight = 0;
    // The water's volume, from the grid, at points in the grid's box.
    godot::RID m_map;
    double m_fallingShare = 0; // of the volume, beyond the lip: the particles falling at the start
    std::array<float, 3> m_corner{}; // of the grid's box, in the game's coordinates
    float m_mapCell = 0; // metres between its points
    std::array<std::uint32_t, 3> m_mapSize{};

    PlayfieldGround m_sheetGround; // the ground's heights, for the sheet to lie on where it runs thin
    FallSheetFrame m_sheet;
    std::vector<float> m_sheetHeights; // the river plane's, at each of its rows and columns
    WaterVertexLook m_vertexLook; // of the river's water, as the planes have it
    godot::MeshInstance3D *m_sheetNode = nullptr;
    godot::ReflectionProbe *m_probe = nullptr; // what the water mirrors of the gorge around it
    godot::PackedByteArray m_volumeBytes; // the density map, as read back last
    std::atomic<bool> m_reading = false; // whether a read of the density map is on its way
};

} // namespace neweden

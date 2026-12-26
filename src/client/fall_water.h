// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "background_work.h"
#include "fall_lip.h"
#include "fluid_surface_effect.h"
#include "liquid_shape.h"
#include "liquid_surface.h"
#include "playfield_ground.h"
#include "playfield_water.h"
#include "water_mesh.h"

#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/rid.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace godot {
class Light3D;
class ReflectionProbe;
class RenderingDevice;
}

namespace neweden {

// A fall of water (not lava).
struct WaterFall
{
    std::uint32_t still = 0; // the still type of the water it runs into or out of
    FallGuide guide;
    // Which river's water falls there, if the guide starts at that river's own lip (fallFrom());
    // -1 if it's the game's own.
    std::int32_t grid = -1;
    // The water at the lip, which is what falls: that river's, or as much as the placed fall states.
    // Empty if nothing says how much: then as much comes as stands between the ground and the level
    // there.
    std::vector<LipFlow> flow{};
};

// What all falls of a playfield have in common on the graphics card: their kernels and the ground.
class FallKernels
{
public:
    // Null, with error set, if simulated water can't run.
    static std::shared_ptr<const FallKernels> create(const PlayfieldGround &ground,
                                                     std::string &error);
    ~FallKernels();
    FallKernels(const FallKernels &) = delete;
    FallKernels &operator=(const FallKernels &) = delete;

    godot::RenderingDevice *device = nullptr;
    std::vector<godot::RID> shaders; // the pipelines go with them
    std::vector<godot::RID> pipelines;
    godot::RID heights; // the ground's
    PlayfieldGround ground; // only its heights

private:
    FallKernels() = default;
};

// Water that runs down a fall, simulated on the GPU with the Position Based Material Point Method
// (see fall_water_kernels.h) and drawn by surface() from its grid. One for each fall.
class FallWater : public godot::Node3D
{
    GDCLASS(FallWater, godot::Node3D)

public:
    ~FallWater() override;

    // Draws the water, on the camera that shows it; null if there's none.
    godot::Ref<FluidSurfaceEffect> surface() const { return m_surface; }

    // The playfield's falls, as the game has them.
    static std::vector<WaterFall> findFalls(std::span<const WaterTriangle> water,
                                            const PlayfieldGround &ground);

    // Simulates the fall. Count is the most particles that carry its water, at least 1. Returns
    // false and sets error if it can't run. The water looks like the playfield's lakes. It's already
    // falling then: it's run on until it falls as it's going to, which waits for the device, but no
    // longer than about this many seconds.
    bool load(const WaterFall &fall, const std::shared_ptr<const FallKernels> &kernels,
              std::uint32_t playfield, std::uint32_t count, double longest, std::string &error);

    // The water mirrors the sky, which is as bright as RubiKaSky::daylight(), and the sun, which
    // shines from its light; null for none.
    void setLight(float daylight, const godot::Light3D *sun);

    // Where its sheet takes over from the river's surface, for buildWaterMesh().
    const WaterCut &cut() const { return m_cut; }
    // Draws its water as that sheet, with the water's material (LiquidSurface::waterMaterial()),
    // and no longer by surface()'s ray march, which keeps the mist. The mesh was built with the
    // cut, as it is now: the sheet's edge gets the mesh's own vertices there.
    void drawAsSheet(const WaterCut &cut, const WaterMesh &mesh, const RiverPicture &rivers,
                     const godot::Ref<godot::ShaderMaterial> &material);

    void _process(double seconds) override;

protected:
    static void _bind_methods();

private:
    struct Settings; // the kernels' push constant

    // As load(), without running it on. InAir is how many of the particles, of 1, are on their way
    // down at a time if they fall freely.
    bool setUp(const WaterFall &fall, const std::shared_ptr<const FallKernels> &kernels,
               std::uint32_t playfield, std::uint32_t count, double inAir, std::string &error);
    bool isInView() const;
    void step(double seconds);
    void run(int steps, bool draws);
    // Runs the water on until what the first step put there has gone by, or for about longest
    // seconds, or until it runs short of particles.
    void runOn(double longest);
    void freeAll();
    // The density map, read back from the GPU on the render thread: handed to startSheet() on the
    // main thread, which has buildSheet() run in the background. A reading can come in after its
    // fall is gone, as when the client closes, so it only knows the fall's instance id.
    static void densityRead(const godot::PackedByteArray &bytes, std::uint64_t fall);
    static void passOn(const godot::PackedByteArray &bytes, std::uint64_t fall);
    void startSheet(const godot::PackedByteArray &bytes);
    // The arrays of the sheet's mesh, by m_volumeBytes as it was at this step; empty if it has none.
    // Changes only m_found, m_thick, m_wet, m_foundFrame and m_isOnRock, and one runs at a time.
    godot::Array buildSheet(std::uint32_t frame);
    // For each point of the sheet, row by row from the cut on. Thick is only for those below the lip.
    struct Sheet
    {
        std::vector<std::array<float, 3>> grid; // along, height, across
        std::vector<float> clear; // metres clear of the rock
        std::vector<float> thick; // metres from its front to its back
        std::vector<float> inside; // metres in from its side
        std::vector<float> lipAt; // the level at the lip above it
        std::vector<float> made; // and that of the sheet's first row
        std::array<float, 2> water{}; // from where to where across there's water in the river's picture
        bool followsWater = false; // each column is the way of its water, FallPath::Spacing a row
    };
    // The sheet of water that mostly runs down the rock: along the ways that it takes there, from the
    // rows before the lip and the columns that it comes over in.
    godot::Array sheetOnRock(std::vector<std::array<float, 3>> grid, std::size_t firstFlowing,
                             std::size_t lastFlowing) const;
    godot::Array meshOf(const Sheet &sheet) const;
    void showSheet(const godot::Array &arrays);
    // The water's volume at a place in the game's coordinates, in the map's units (630 full).
    float volumeAt(float x, float y, float z) const;

    std::shared_ptr<const FallKernels> m_kernels;
    godot::RenderingDevice *m_device = nullptr;
    std::vector<godot::RID> m_buffers; // the uniform sets go with them
    std::vector<godot::RID> m_sets;
    godot::Ref<FluidSurfaceEffect> m_surface;
    std::uint32_t m_count = 0; // of particles
    std::uint32_t m_frame = 0; // steps so far
    double m_left = 0; // seconds that have passed since the last one
    std::uint32_t m_flip = 0; // which of the two grids the particles scattered into last
    float m_cell = 0; // metres between the grid's nodes
    std::array<std::uint32_t, 3> m_gridSize{};
    std::uint32_t m_strips = 0; // of the lip
    float m_lip = 0; // along
    float m_inlet = 0; // metres before it that the river's water comes in at
    double m_perStep = 0; // particles that the river brings in each step
    double m_due = 0; // of those, the part of one that's left over
    std::uint32_t m_serial = 0; // of the next one to come in
    double m_seconds = 0; // that water takes to fall
    bool m_runsShort = false; // whether hardly any particles are left to come in
    std::array<float, 2> m_way{};
    float m_drainLevel = 0;
    float m_pool = 0; // the level of the pool it falls into
    float m_beyond = 0;
    WaterLook m_look; // of the playfield's lakes
    // The water's volume, from the grid, at points in the grid's box.
    godot::RID m_map;
    godot::RID m_entered; // of the buffers: how many particles asked to come in, in the last step
    std::array<float, 3> m_corner{}; // of the grid's box, in the game's coordinates
    float m_mapCell = 0; // metres between its points
    std::array<std::uint32_t, 3> m_mapSize{};

    // Its sheet: rows along the river's surface from the cut to the lip, then down the fall, where
    // the water has a front and a back.
    struct EdgeVertex // of the water's mesh, on the cut
    {
        godot::Vector3 place;
        std::array<float, 4> river{}; // CUSTOM1
    };
    WaterCut m_cut; // its columns are the sheet's, and its rows those before the lip
    std::vector<LipFlow> m_flow; // the water that comes over the lip
    std::vector<float> m_lipLevels; // of that water, for each column
    float m_level = 0; // of all of it, on the whole
    std::int32_t m_grid = -1; // of WaterFall
    RiverPicture m_rivers;
    // For each point of the sheet before the lip, row by row, where it has a vertex of the mesh's.
    std::vector<std::optional<EdgeVertex>> m_edge;
    WaterVertexLook m_vertexLook; // of the river's water
    godot::MeshInstance3D *m_sheetNode = nullptr;
    godot::ReflectionProbe *m_probe = nullptr; // what the water mirrors of the gorge around it
    godot::PackedByteArray m_volumeBytes; // the density map, as read back last
    // For each point of the sheet below the lip, as evened out over time: metres from the rock to the
    // water's front, and from there to its back; and how much of the time there was water, from 0 to
    // 1. And the step that they are from.
    std::vector<float> m_found;
    std::vector<float> m_thick;
    std::vector<float> m_wet;
    std::uint32_t m_foundFrame = 0;
    // Whether most of the water runs down the rock instead of falling free of it; by the first sheet.
    std::optional<bool> m_isOnRock;
    // Whether a read of the density map is on its way, or the sheet from it.
    std::atomic<bool> m_reading = false;
    godot::Array m_sheetArrays; // from the last buildSheet() in the background
    std::unique_ptr<BackgroundWork> m_sheetWork; // after all that it uses
};

} // namespace neweden

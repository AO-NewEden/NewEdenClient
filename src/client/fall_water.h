// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "fluid_surface_effect.h"
#include "playfield_ground.h"
#include "playfield_water.h"

#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/variant/rid.hpp>

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace godot {
class RenderingDevice;
}

namespace neweden {

// Water that runs down a fall, simulated as particles on the GPU (see fall_water_kernels.h) and
// drawn by surface(). Only the fall nearest to a place, for measuring.
class FallWater : public godot::Node3D
{
    GDCLASS(FallWater, godot::Node3D)

public:
    ~FallWater() override;

    // Draws the water, on the camera that shows it; null if there's none.
    godot::Ref<FluidSurfaceEffect> surface() const { return m_surface; }

    // Count is rounded up to a power of two; 0 shows none. Near is x and z in the game's
    // coordinates. Returns false and sets error if it can't run.
    bool load(std::span<const WaterTriangle> water, const PlayfieldGround &ground,
              std::array<float, 2> near, std::uint32_t count, std::string &error);

    // The water mirrors the sky, which is as bright as RubiKaSky::daylight().
    void setDaylight(float daylight);

    void _process(double seconds) override;

protected:
    static void _bind_methods();

private:
    struct Settings; // the kernels' push constant

    void step(double seconds);
    void freeAll();

    godot::RenderingDevice *m_device = nullptr;
    std::vector<godot::RID> m_buffers;
    std::vector<godot::RID> m_shaders; // the pipelines and uniform sets go with them
    std::vector<godot::RID> m_pipelines;
    std::vector<godot::RID> m_sets;
    godot::Ref<FluidSurfaceEffect> m_surface;
    std::uint32_t m_count = 0;
    std::uint32_t m_frame = 0;
    std::uint32_t m_profileCount = 0;
    std::uint32_t m_widthCount = 0;
    std::array<float, 2> m_way{};
    float m_drainLevel = 0;
    float m_beyond = 0;
    float m_rate = 0; // particles released a second
    double m_toRelease = 0; // that weren't released yet
    float m_cellSize = 1;
    std::uint32_t m_gridWidth = 0;
    std::uint32_t m_gridHeight = 0;
};

} // namespace neweden

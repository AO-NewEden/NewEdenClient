// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "river_grid.h"

#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/variant/rid.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace godot {
class RenderingDevice;
}

namespace neweden {

// A river's water, simulated on the GPU as ShallowWater does it (see river_water_kernels.h). One
// for each RiverGrid.
class RiverWater : public godot::Node3D
{
    GDCLASS(RiverWater, godot::Node3D)

public:
    // The most steps that one advance() runs.
    static constexpr int MostSteps = 4;

    ~RiverWater() override;

    // Puts the grid's water on the device as it starts. Returns false and sets error if it can't
    // run there. The device has to outlive this.
    bool load(godot::RenderingDevice *device, const RiverGrid &grid, std::string &error);

    // Runs the water on by some seconds, in no more steps than MostSteps. What time is left over
    // is run by the next ones, up to a limit: past that the water runs slower. On the render
    // thread, if the device is the renderer's.
    void advance(double seconds);

    // Runs the water on until it flows as it's going to, so that nobody sees the river start. Waits
    // for the device meanwhile. On the render thread, if the device is the renderer's.
    void settle();

    // Its water now: for each cell, row by row, four floats, as ShallowWater::Cell has them.
    godot::RID cells() const { return m_cells[m_flip]; }

    void _process(double seconds) override;

protected:
    static void _bind_methods();

private:
    struct Settings; // the kernels' push constant

    void freeAll();

    godot::RenderingDevice *m_device = nullptr;
    std::vector<godot::RID> m_buffers;
    std::array<godot::RID, 2> m_cells; // of the buffers: the water now, and at the step's end
    std::vector<godot::RID> m_shaders; // the pipelines and uniform sets go with them
    std::vector<godot::RID> m_pipelines;
    std::array<std::vector<godot::RID>, 2> m_sets; // each kernel's, for either flip
    std::size_t m_flip = 0; // which of m_cells is the water now
    std::uint32_t m_columns = 0;
    std::uint32_t m_rows = 0;
    float m_cellSize = 0;
};

} // namespace neweden

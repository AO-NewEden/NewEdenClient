// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "river_grid.h"
#include "shallow_water.h"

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
    // run there. The device has to outlive this, and so does the picture: one of all rivers
    // (RiverAtlas), rgba32f, that every advance() draws this water into at its place. Each texel
    // has the water's level there, its speed across Godot's x and z, and its foam, which is -1
    // where there's no water.
    bool load(godot::RenderingDevice *device, const RiverGrid &grid, const godot::RID &picture,
              std::array<std::uint32_t, 2> place, std::string &error);

    // Runs the water on by some seconds, in no more steps than MostSteps. What time is left over
    // is run by the next ones, up to a limit: past that the water runs slower. On the render
    // thread, if the device is the renderer's.
    void advance(double seconds);

    // Runs the water on until it flows as it's going to, so that nobody sees the river start. Waits
    // for the device meanwhile, but no longer than about this many seconds: the water is then shown
    // as it is, and comes to rest while it's seen. It runs for ten seconds of its own at the least.
    // On the render thread, if the device is the renderer's.
    void settle(double longest);

    // Its water now, for each cell, row by row, read back from the device. As settle().
    std::vector<ShallowWater::Cell> cells() const;

    void _process(double seconds) override;

protected:
    static void _bind_methods();

private:
    struct Settings; // the kernels' push constant

    void freeAll();
    void run(double seconds, bool draws);

    godot::RenderingDevice *m_device = nullptr;
    std::vector<godot::RID> m_buffers;
    godot::RID m_groups; // of the buffers: how many groups the later steps run for
    double m_waiting = 0; // seconds since the water last ran on
    std::array<godot::RID, 2> m_cells; // of the buffers: the water now, and at the step's end
    std::vector<godot::RID> m_shaders; // the pipelines and uniform sets go with them
    std::vector<godot::RID> m_pipelines;
    std::array<std::vector<godot::RID>, 2> m_sets; // each kernel's, for either flip
    std::size_t m_flip = 0; // which of m_cells is the water now
    std::uint32_t m_columns = 0;
    std::uint32_t m_rows = 0;
    std::array<std::uint32_t, 2> m_place{}; // in the picture
    float m_cellSize = 0;
};

} // namespace neweden

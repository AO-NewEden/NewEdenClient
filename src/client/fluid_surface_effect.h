// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <godot_cpp/classes/compositor_effect.hpp>
#include <godot_cpp/classes/render_data.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/vector2i.hpp>

#include <array>
#include <atomic>
#include <cstdint>

namespace godot {
class RenderingDevice;
}

namespace neweden {

// Draws simulated water (FallWater) as a liquid surface: each particle is splatted as a ball into
// a picture of how far the water is and how thick, which is smoothed and then shaded over the
// scene (fluid_surface_kernels.h). It runs on the lit picture, before the display transform.
class FluidSurfaceEffect : public godot::CompositorEffect
{
    GDCLASS(FluidSurfaceEffect, godot::CompositorEffect)

public:
    FluidSurfaceEffect();
    ~FluidSurfaceEffect() override;

    // The particles' buffer, as FallWater keeps it; an invalid one draws nothing. Particles whose
    // ball hardly any other covers on the screen are drawn as mist.
    void showParticles(const godot::RID &positions, std::uint32_t count);
    // What the water mirrors: an sRGB colour (converted to the working space here) as bright as
    // the light is.
    void setSky(const godot::Color &sky, float light);

    void _render_callback(int32_t type, godot::RenderData *data) override;

protected:
    static void _bind_methods() {}

private:
    bool prepare(); // on the render thread; false after reporting why
    void makeImages(godot::Vector2i size);
    void freeImages();

    godot::RenderingDevice *m_device = nullptr;
    std::array<godot::RID, 6> m_shaders{}; // pipelines go with them
    std::array<godot::RID, 6> m_pipelines{};
    godot::RID m_camera; // uniform buffer
    godot::RID m_sampler;
    // Nearest, thickness, smooth a and b, behind, mist, coverage.
    std::array<godot::RID, 7> m_images{};
    godot::Vector2i m_size;
    godot::RID m_positions;
    std::atomic<std::uint32_t> m_count = 0;
    std::array<std::atomic<float>, 3> m_sky{};
    bool m_failed = false;
};

} // namespace neweden

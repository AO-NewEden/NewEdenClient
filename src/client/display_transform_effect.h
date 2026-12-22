// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <godot_cpp/classes/compositor_effect.hpp>
#include <godot_cpp/classes/render_data.hpp>
#include <godot_cpp/variant/rid.hpp>

namespace godot {
class RenderingDevice;
}

namespace neweden {

// Shows the scene, lit in the working space, through OpenColorIO's display transform
// (display_transform.h), in place of Godot's tonemapper. It runs once the scene is drawn, before
// Godot's own post-processing, which must leave the colours alone: Godot's tonemapper stays
// linear, and the sRGB encoding Godot adds at the end is undone here first.
class DisplayTransformEffect : public godot::CompositorEffect
{
    GDCLASS(DisplayTransformEffect, godot::CompositorEffect)

public:
    DisplayTransformEffect();
    ~DisplayTransformEffect() override;

    void _render_callback(int32_t type, godot::RenderData *data) override;

protected:
    static void _bind_methods() {}

private:
    // On the render thread. False, after reporting why, if the transform can't run.
    bool prepare();

    godot::RenderingDevice *m_device = nullptr;
    godot::RID m_shader;
    godot::RID m_pipeline;
    bool m_failed = false;
};

} // namespace neweden

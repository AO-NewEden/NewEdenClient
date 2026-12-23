// SPDX-License-Identifier: GPL-3.0-only
#include "underwater_view.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/viewport.hpp>

#include <cmath>

namespace neweden {

namespace {

constexpr std::uint32_t LiquidLayer = 2; // the render layer the liquids are in, as liquid_surface.cpp's
constexpr int Last = 127; // the render priority that draws it after every other see-through thing

} // namespace

bool UnderwaterView::load(std::span<const WaterBody> bodies, const PlayfieldGround &ground,
                          std::uint32_t playfield, std::string &error)
{
    m_cell = ground.cellSize;
    m_width = ground.gridWidth;
    m_height = ground.gridHeight;
    m_bodyAt.assign(std::size_t(m_width) * m_height, -1);
    m_levelAt.assign(m_bodyAt.size(), 0);
    m_looks.clear();
    for (std::size_t b = 0; b < bodies.size(); ++b) {
        m_looks.push_back(waterLookOf(bodies[b].type, playfield));
        for (std::size_t i = 0; i < bodies[b].points.size(); ++i) {
            const std::uint32_t point = bodies[b].points[i];
            // Where two meet, the higher one is what the camera is under.
            if (m_bodyAt[point] < 0 || m_levelAt[point] < bodies[b].levels[i]) {
                m_bodyAt[point] = std::int32_t(b);
                m_levelAt[point] = bodies[b].levels[i];
            }
        }
    }

    const godot::Ref<godot::Shader> shader =
            godot::ResourceLoader::get_singleton()->load("res://underwater.gdshader");
    if (shader.is_null()) {
        error = "the shader for the view from inside water is missing";
        return false;
    }
    m_material.instantiate();
    m_material->set_shader(shader);
    m_material->set_render_priority(Last);
    godot::Ref<godot::QuadMesh> quad;
    quad.instantiate();
    quad->set_size({2, 2});
    set_mesh(quad);
    set_material_override(m_material);
    set_layer_mask(LiquidLayer);
    set_extra_cull_margin(16384); // it's drawn over the screen, wherever it stands
    set_cast_shadows_setting(godot::GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
    set_visible(false);
    set_process(true);
    return true;
}

void UnderwaterView::_process(double)
{
    const godot::Camera3D *camera = get_viewport() ? get_viewport()->get_camera_3d() : nullptr;
    if (!camera || m_bodyAt.empty() || m_material.is_null()) {
        set_visible(false);
        return;
    }
    // The game's z runs the other way from Godot's.
    const godot::Vector3 eye = camera->get_global_position();
    const long column = std::lround(eye.x / m_cell);
    const long row = std::lround(-eye.z / m_cell);
    if (column < 0 || row < 0 || column >= long(m_width) || row >= long(m_height)) {
        set_visible(false);
        return;
    }
    const std::size_t point = std::size_t(row) * m_width + std::size_t(column);
    const bool inWater = m_bodyAt[point] >= 0 && eye.y < m_levelAt[point];
    set_visible(inWater);
    if (!inWater)
        return;
    set_global_position(eye);
    const WaterLook &look = m_looks[std::size_t(m_bodyAt[point])];
    m_material->set_shader_parameter("level", m_levelAt[point]);
    m_material->set_shader_parameter("colour", look.colour);
    m_material->set_shader_parameter("clear", look.clear);
}

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#include "sky_depth.h"

#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/viewport_texture.hpp>

#include <cmath>

namespace neweden {

namespace {

constexpr float Above = 1500; // metres; higher than anything in a playfield
constexpr float Deep = 3000; // metres it sees down to

} // namespace

void SkyDepth::_bind_methods()
{
}

void SkyDepth::start(godot::Camera3D *follow)
{
    m_follow = follow;
    if (!m_viewport) {
        m_viewport = memnew(godot::SubViewport);
        m_viewport->set_size(godot::Vector2i(Texels, Texels));
        m_viewport->set_use_hdr_2d(true); // its values pass through unchanged
        m_viewport->set_msaa_3d(godot::Viewport::MSAA_DISABLED);
        m_viewport->set_screen_space_aa(godot::Viewport::SCREEN_SPACE_AA_DISABLED);
        m_viewport->set_use_taa(false);
        m_viewport->set_use_debanding(false);
        m_viewport->set_update_mode(godot::SubViewport::UPDATE_DISABLED);
        add_child(m_viewport);

        godot::Ref<godot::Environment> nothing;
        nothing.instantiate();
        nothing->set_background(godot::Environment::BG_COLOR);
        nothing->set_bg_color(godot::Color(0, 0, 0, 1)); // blue 0: no object
        nothing->set_tonemapper(godot::Environment::TONE_MAPPER_LINEAR);
        nothing->set_ambient_source(godot::Environment::AMBIENT_SOURCE_DISABLED);

        m_camera = memnew(godot::Camera3D);
        m_camera->set_projection(godot::Camera3D::PROJECTION_ORTHOGONAL);
        m_camera->set_size(Size);
        m_camera->set_near(1);
        m_camera->set_far(Deep);
        m_camera->set_cull_mask(1u << (SkyLayer - 1));
        m_camera->set_environment(nothing);
        // Looking straight down, with the top of its picture towards -z.
        m_camera->set_rotation_degrees(godot::Vector3(-90, 0, 0));
        m_viewport->add_child(m_camera);
        m_camera->set_current(true);

        godot::RenderingServer::get_singleton()->global_shader_parameter_set(
                "sky_depth", m_viewport->get_texture());
    }
    if (m_follow)
        centre(m_follow->get_global_position());
}

void SkyDepth::_process(double)
{
    if (!m_follow || !m_viewport)
        return;
    const godot::Vector3 place = m_follow->get_global_position();
    if (std::abs(place.x - m_centre.x) > Step || std::abs(place.z - m_centre.y) > Step)
        centre(place);
}

void SkyDepth::centre(const godot::Vector3 &place)
{
    m_centre = godot::Vector2(std::round(place.x / Step) * Step, std::round(place.z / Step) * Step);
    m_camera->set_global_position(godot::Vector3(m_centre.x, Above, m_centre.y));
    m_viewport->set_update_mode(godot::SubViewport::UPDATE_ONCE);
    auto *server = godot::RenderingServer::get_singleton();
    server->global_shader_parameter_set("sky_origin", m_centre - godot::Vector2(Size, Size) / 2);
    server->global_shader_parameter_set("sky_size", Size);
}

} // namespace neweden

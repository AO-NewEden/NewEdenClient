// SPDX-License-Identifier: GPL-3.0-only
#include "snow_fall.h"

#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>

#include <random>

namespace neweden {

namespace {

constexpr int Flakes = 9000; // when it snows hardest
constexpr float Everywhere = 100000; // metres; it goes along with the camera, so it's always in view

} // namespace

void SnowFall::_bind_methods()
{
}

bool SnowFall::load()
{
    const godot::Ref<godot::Shader> shader =
            godot::ResourceLoader::get_singleton()->load("res://snow_fall.gdshader");
    if (shader.is_null())
        return false;
    godot::Ref<godot::ShaderMaterial> material;
    material.instantiate();
    material->set_shader(shader);

    std::minstd_rand random(2);
    const auto next = [&random] { return float(random() - random.min()) / float(random.max()); };
    godot::PackedFloat32Array instances;
    for (int i = 0; i < Flakes; ++i) {
        for (const float value : {1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f})
            instances.push_back(value);
        for (int k = 0; k < 4; ++k)
            instances.push_back(next());
    }
    godot::Ref<godot::QuadMesh> quad;
    quad.instantiate();
    godot::Ref<godot::MultiMesh> flakes;
    flakes.instantiate();
    flakes->set_transform_format(godot::MultiMesh::TRANSFORM_3D);
    flakes->set_use_custom_data(true);
    flakes->set_mesh(quad);
    flakes->set_instance_count(Flakes);
    flakes->set_buffer(instances);

    set_multimesh(flakes);
    set_material_override(material);
    set_cast_shadows_setting(SHADOW_CASTING_SETTING_OFF);
    set_custom_aabb(godot::AABB(godot::Vector3(-Everywhere, -Everywhere, -Everywhere),
                                godot::Vector3(2, 2, 2) * Everywhere));
    hide();
    return true;
}

void SnowFall::setSnowfall(float snowfall)
{
    set_visible(snowfall > 0);
    const godot::Ref<godot::ShaderMaterial> material = get_material_override();
    if (material.is_valid())
        material->set_shader_parameter("snowfall", snowfall);
}

} // namespace neweden

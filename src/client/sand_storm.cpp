// SPDX-License-Identifier: GPL-3.0-only
#include "sand_storm.h"

#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader_material.hpp>

#include <random>

namespace neweden {

namespace {

constexpr int Billows = 130;
constexpr int Grains = 1800;
constexpr float Everywhere = 100000; // metres; it goes along with the camera, so it's always in view

} // namespace

void SandStorm::_bind_methods()
{
}

bool SandStorm::load()
{
    const godot::Ref<godot::Material> material =
            godot::ResourceLoader::get_singleton()->load("res://sand.tres");
    if (material.is_null())
        return false;

    std::minstd_rand random(1);
    const auto next = [&random] { return float(random() - random.min()) / float(random.max()); };
    godot::PackedFloat32Array instances;
    for (int i = 0; i < Billows + Grains; ++i) {
        for (const float value : {1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f})
            instances.push_back(value);
        for (int k = 0; k < 3; ++k)
            instances.push_back(next());
        instances.push_back((i < Billows ? 0.0f : 1.0f) + next() * 0.99f);
    }
    godot::Ref<godot::QuadMesh> quad;
    quad.instantiate();
    godot::Ref<godot::MultiMesh> sand;
    sand.instantiate();
    sand->set_transform_format(godot::MultiMesh::TRANSFORM_3D);
    sand->set_use_custom_data(true);
    sand->set_mesh(quad);
    sand->set_instance_count(Billows + Grains);
    sand->set_buffer(instances);

    set_multimesh(sand);
    set_material_override(material);
    set_cast_shadows_setting(SHADOW_CASTING_SETTING_OFF);
    set_custom_aabb(godot::AABB(godot::Vector3(-Everywhere, -Everywhere, -Everywhere),
                                godot::Vector3(2, 2, 2) * Everywhere));
    hide();
    return true;
}

void SandStorm::setStorm(float storm)
{
    set_visible(storm > 0);
    const godot::Ref<godot::ShaderMaterial> material = get_material_override();
    if (material.is_valid())
        material->set_shader_parameter("storm", storm);
}

} // namespace neweden

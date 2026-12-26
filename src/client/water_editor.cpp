// SPDX-License-Identifier: GPL-3.0-only
#include "water_editor.h"

#include "playfield_water.h"
#include "water_nodes.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/editor_node3d_gizmo.hpp>
#include <godot_cpp/classes/editor_undo_redo_manager.hpp>
#include <godot_cpp/classes/geometry3d.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/variant/plane.hpp>

#include <algorithm>
#include <array>
#include <utility>

namespace neweden {

namespace {

constexpr float Farthest = 500; // metres that a handle can be pulled out to

enum FallHandle { LeftEnd, RightEnd, Foot };

struct Look
{
    int kind;
    const char *name;
    godot::Color colour;
};

const std::array<Look, 5> Looks{{
        {StillLiquid::Plain, "water", {0.15f, 0.45f, 0.9f, 0.55f}},
        {StillLiquid::Swamp, "swamp", {0.3f, 0.45f, 0.15f, 0.65f}},
        {StillLiquid::Toxic, "toxic", {0.5f, 0.9f, 0.1f, 0.6f}},
        {StillLiquid::Brown, "brown", {0.45f, 0.3f, 0.15f, 0.65f}},
        {StillLiquid::BlueGreen, "blue-green", {0.1f, 0.7f, 0.65f, 0.55f}},
}};

const char *materialOf(int kind)
{
    const auto look = std::ranges::find(Looks, kind, &Look::kind);
    return look != Looks.end() ? look->name : Looks.front().name;
}

// How far along an axis from the node, in its own coordinates, the mouse points to.
float alongAxis(const godot::Node3D *node, godot::Vector3 from, godot::Vector3 axis,
                const godot::Camera3D *camera, godot::Vector2 mouse)
{
    const godot::Vector3 eye = camera->project_ray_origin(mouse);
    const godot::Vector3 far = eye + camera->project_ray_normal(mouse) * camera->get_far();
    const godot::PackedVector3Array closest =
            godot::Geometry3D::get_singleton()->get_closest_points_between_segments(
                    node->to_global(from), node->to_global(from + axis * Farthest), eye, far);
    return float(node->to_local(closest[0]).distance_to(from));
}

} // namespace

void WaterGizmos::_bind_methods()
{
}

WaterGizmos::WaterGizmos()
{
    for (const Look &look : Looks) {
        godot::Ref<godot::StandardMaterial3D> material;
        material.instantiate();
        material->set_shading_mode(godot::BaseMaterial3D::SHADING_MODE_UNSHADED);
        material->set_transparency(godot::BaseMaterial3D::TRANSPARENCY_ALPHA);
        material->set_cull_mode(godot::BaseMaterial3D::CULL_DISABLED);
        material->set_albedo(look.colour);
        add_material(look.name, material);
    }
    create_handle_material("handles");
}

bool WaterGizmos::_has_gizmo(godot::Node3D *node) const
{
    return godot::Object::cast_to<Lake>(node) || godot::Object::cast_to<River>(node)
           || godot::Object::cast_to<Waterfall>(node);
}

godot::String WaterGizmos::_get_gizmo_name() const
{
    return "Water";
}

void WaterGizmos::_redraw(const godot::Ref<godot::EditorNode3DGizmo> &gizmo)
{
    gizmo->clear();
    godot::PackedVector3Array triangles, handles;
    godot::PackedInt32Array ids;
    int kind = 0;
    godot::Node3D *node = gizmo->get_node_3d();
    if (const auto *lake = godot::Object::cast_to<Lake>(node)) {
        triangles = lake->triangles();
        kind = lake->kind();
    } else if (const auto *river = godot::Object::cast_to<River>(node)) {
        triangles = river->triangles();
        kind = river->kind();
        for (int i = 0; i < river->widths().size() && !river->sections().empty(); ++i) {
            const River::Section section = river->sectionAt(i);
            for (const int side : {0, 1}) {
                handles.push_back(section.middle
                                  + section.side * section.width * (side == 0 ? 0.5f : -0.5f));
                ids.push_back(2 * i + side);
            }
        }
    } else if (const auto *fall = godot::Object::cast_to<Waterfall>(node)) {
        triangles = fall->triangles();
        kind = fall->kind();
        handles = {{-fall->width() / 2, 0, 0},
                   {fall->width() / 2, 0, 0},
                   {0, -fall->drop(), -fall->reach()}};
        ids = {LeftEnd, RightEnd, Foot};
    }
    if (!triangles.is_empty()) {
        godot::Array arrays;
        arrays.resize(godot::Mesh::ARRAY_MAX);
        arrays[godot::Mesh::ARRAY_VERTEX] = triangles;
        godot::Ref<godot::ArrayMesh> mesh;
        mesh.instantiate();
        mesh->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays);
        gizmo->add_mesh(mesh, get_material(materialOf(kind), gizmo));
        gizmo->add_collision_triangles(mesh->generate_triangle_mesh());
    }
    if (!handles.is_empty())
        gizmo->add_handles(handles, get_material("handles", gizmo), ids);
}

godot::String WaterGizmos::_get_handle_name(const godot::Ref<godot::EditorNode3DGizmo> &gizmo,
                                            int32_t id, bool) const
{
    if (godot::Object::cast_to<River>(gizmo->get_node_3d()))
        return godot::vformat("Width at point %d", id / 2);
    return id == Foot ? "Foot" : "Width";
}

godot::Variant WaterGizmos::_get_handle_value(const godot::Ref<godot::EditorNode3DGizmo> &gizmo,
                                              int32_t id, bool) const
{
    if (const auto *river = godot::Object::cast_to<River>(gizmo->get_node_3d()))
        return river->widths();
    if (const auto *fall = godot::Object::cast_to<Waterfall>(gizmo->get_node_3d()))
        return id == Foot ? godot::Variant(godot::Vector2(fall->reach(), fall->drop()))
                          : godot::Variant(fall->width());
    return {};
}

void WaterGizmos::_set_handle(const godot::Ref<godot::EditorNode3DGizmo> &gizmo, int32_t id, bool,
                              godot::Camera3D *camera, const godot::Vector2 &mouse)
{
    godot::Node3D *node = gizmo->get_node_3d();
    if (auto *river = godot::Object::cast_to<River>(node)) {
        const River::Section section = river->sectionAt(id / 2);
        const float half = alongAxis(river, section.middle,
                                     id % 2 == 0 ? section.side : -section.side, camera, mouse);
        godot::PackedFloat32Array widths = river->widths();
        widths.set(id / 2, std::max(2 * half, 0.5f));
        river->setWidths(widths);
        return;
    }
    auto *fall = godot::Object::cast_to<Waterfall>(node);
    if (!fall)
        return;
    if (id != Foot) {
        fall->setWidth(
                2 * alongAxis(fall, {}, {id == LeftEnd ? -1.0f : 1.0f, 0, 0}, camera, mouse));
        return;
    }
    // The foot moves in the upright plane that the water falls in.
    const godot::Plane plane(fall->get_global_basis().get_column(0).normalized(), fall->lip());
    godot::Vector3 place;
    if (plane.intersects_ray(camera->project_ray_origin(mouse), camera->project_ray_normal(mouse),
                             &place)) {
        const godot::Vector3 local = fall->to_local(place);
        fall->setDrop(float(-local.y));
        fall->setReach(float(-local.z));
    }
}

void WaterGizmos::_commit_handle(const godot::Ref<godot::EditorNode3DGizmo> &gizmo, int32_t id,
                                 bool, const godot::Variant &before, bool isCancelled)
{
    godot::Node3D *node = gizmo->get_node_3d();
    // Each property that the handle changes, with its value from before.
    std::vector<std::pair<const char *, godot::Variant>> changed;
    if (godot::Object::cast_to<River>(node)) {
        changed = {{"widths", before}};
    } else if (id == Foot) {
        const godot::Vector2 was = before;
        changed = {{"reach", was.x}, {"drop", was.y}};
    } else {
        changed = {{"width", before}};
    }
    if (isCancelled || !m_plugin) {
        for (const auto &[name, value] : changed)
            node->set(name, value);
        return;
    }
    godot::EditorUndoRedoManager *undo = m_plugin->get_undo_redo();
    undo->create_action(id == Foot && changed.size() > 1 ? "Move Waterfall Foot"
                                                         : "Change Water Width");
    for (const auto &[name, value] : changed) {
        undo->add_do_property(node, name, node->get(name));
        undo->add_undo_property(node, name, value);
    }
    undo->commit_action();
}

void WaterEditor::_bind_methods()
{
}

void WaterEditor::_notification(int what)
{
    if (what == NOTIFICATION_ENTER_TREE) {
        m_gizmos.instantiate();
        m_gizmos->setPlugin(this);
        add_node_3d_gizmo_plugin(m_gizmos);
    } else if (what == NOTIFICATION_EXIT_TREE) {
        remove_node_3d_gizmo_plugin(m_gizmos);
        m_gizmos.unref();
    }
}

} // namespace neweden

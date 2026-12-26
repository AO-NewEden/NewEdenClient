// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <godot_cpp/classes/editor_node3d_gizmo_plugin.hpp>
#include <godot_cpp/classes/editor_plugin.hpp>

namespace neweden {

// Shows lakes, rivers and waterfalls in the editor as flat, see-through surfaces that can be
// clicked. Rivers have handles for their width at each point, waterfalls for the ends of their lip
// and for their foot. The points of lakes and rivers are edited with Godot's own tools for paths.
class WaterGizmos : public godot::EditorNode3DGizmoPlugin
{
    GDCLASS(WaterGizmos, godot::EditorNode3DGizmoPlugin)

public:
    WaterGizmos();
    void setPlugin(godot::EditorPlugin *plugin) { m_plugin = plugin; }

    bool _has_gizmo(godot::Node3D *node) const override;
    godot::String _get_gizmo_name() const override;
    void _redraw(const godot::Ref<godot::EditorNode3DGizmo> &gizmo) override;
    godot::String _get_handle_name(const godot::Ref<godot::EditorNode3DGizmo> &gizmo, int32_t id,
                                   bool isSecondary) const override;
    godot::Variant _get_handle_value(const godot::Ref<godot::EditorNode3DGizmo> &gizmo, int32_t id,
                                     bool isSecondary) const override;
    void _set_handle(const godot::Ref<godot::EditorNode3DGizmo> &gizmo, int32_t id,
                     bool isSecondary, godot::Camera3D *camera,
                     const godot::Vector2 &mouse) override;
    void _commit_handle(const godot::Ref<godot::EditorNode3DGizmo> &gizmo, int32_t id,
                        bool isSecondary, const godot::Variant &before, bool isCancelled) override;

protected:
    static void _bind_methods();

private:
    godot::EditorPlugin *m_plugin = nullptr;
};

// Adds them to the editor.
class WaterEditor : public godot::EditorPlugin
{
    GDCLASS(WaterEditor, godot::EditorPlugin)

protected:
    static void _bind_methods();
    void _notification(int what);

private:
    godot::Ref<WaterGizmos> m_gizmos;
};

} // namespace neweden

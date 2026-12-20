// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "sea_map.h"

#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/texture2d.hpp>

#include <string>

namespace neweden {

// Draws the open sea, with waves that break on the shore.
class SeaSurface : public godot::Node3D
{
    GDCLASS(SeaSurface, godot::Node3D)

public:
    void _process(double seconds) override;

    // Replaces the sea. Returns false and sets error if it can't be drawn. An empty map is no error.
    bool load(const SeaMap &sea, float cellSize, std::string &error);

    // The sea map as a texture for shaders (see sea_map.gdshaderinc), or null without a sea.
    const godot::Ref<godot::Texture2D> &map() const { return m_map; }

protected:
    static void _bind_methods();

private:
    godot::Ref<godot::Texture2D> m_map;
    godot::MeshInstance3D *m_water = nullptr; // both are children of this node
    godot::MultiMeshInstance3D *m_spray = nullptr;
};

} // namespace neweden

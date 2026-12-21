// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <godot_cpp/classes/multi_mesh_instance3d.hpp>

namespace neweden {

// The sand that a storm blows past the camera, drawn with sand.gdshader.
class SandStorm : public godot::MultiMeshInstance3D
{
    GDCLASS(SandStorm, godot::MultiMeshInstance3D)

public:
    // Makes the sand. Returns false if its material is missing. It's hidden until it blows.
    bool load();

    // How hard it blows, from 0 to 1.
    void setStorm(float storm);

protected:
    static void _bind_methods();
};

} // namespace neweden

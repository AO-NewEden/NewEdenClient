// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <godot_cpp/classes/multi_mesh_instance3d.hpp>

namespace neweden {

// The snow that falls past the camera during the white Christmas, drawn with snow_fall.gdshader.
class SnowFall : public godot::MultiMeshInstance3D
{
    GDCLASS(SnowFall, godot::MultiMeshInstance3D)

public:
    // Makes the flakes. Returns false if their shader is missing. They're hidden until it snows.
    bool load();

    // How hard it snows, from 0 to 1.
    void setSnowfall(float snowfall);

protected:
    static void _bind_methods();
};

} // namespace neweden

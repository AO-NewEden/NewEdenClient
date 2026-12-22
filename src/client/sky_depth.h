// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/sub_viewport.hpp>

namespace neweden {

// The sky-depth map for snow, as game engines make it: a camera high above, looking straight down,
// draws the height of the highest solid object surface over each place around the player, like a
// shadow map for snowfall. It sees only what is on SkyLayer, which objects fill with
// sky_height.gdshader, and hands its picture to every shader through global shader parameters,
// as sky_depth.gdshaderinc reads them. It draws again as the player moves on.
class SkyDepth : public godot::Node3D
{
    GDCLASS(SkyDepth, godot::Node3D)

public:
    static constexpr int SkyLayer = 20; // a render layer that only this camera sees
    static constexpr float Size = 256; // metres square
    static constexpr int Texels = 1024; // along each side: a quarter metre each
    static constexpr float Step = 32; // metres the player moves before it draws again

    // Starts following the camera, which must not see SkyLayer.
    void start(godot::Camera3D *follow);

    void _process(double seconds) override;

protected:
    static void _bind_methods();

private:
    void centre(const godot::Vector3 &place);

    godot::Camera3D *m_follow = nullptr;
    godot::SubViewport *m_viewport = nullptr;
    godot::Camera3D *m_camera = nullptr;
    godot::Vector2 m_centre;
};

} // namespace neweden

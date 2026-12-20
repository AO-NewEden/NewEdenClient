// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <godot_cpp/classes/node3d.hpp>

namespace neweden {

// The test scene. It draws the playfield chosen on the command line, after "--":
//
//   --game=<the game's folder> --playfield=<id> --view=<x>,<height>,<z>,<turn>,<tilt>
//
// The view is where the camera starts, in the game's coordinates. Turn is in degrees clockwise from
// north, and tilt in degrees above the horizon.
//
// Its scene has to contain a PlayfieldTerrain "Terrain", a LiquidSurface "Liquids", a SeaSurface
// "Sea", a Camera3D "Camera" and a Label "Interface/Message", which shows what went wrong.
class PlayfieldTest : public godot::Node3D
{
    GDCLASS(PlayfieldTest, godot::Node3D)

public:
    void _ready() override;

protected:
    static void _bind_methods();

private:
    godot::String load();
};

} // namespace neweden

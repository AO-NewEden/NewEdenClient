// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "ground_tiles.h"
#include "playfield_ground.h"
#include "playfield_water.h"

#include <godot_cpp/classes/node3d.hpp>

#include <cstdint>
#include <memory>
#include <vector>

namespace neweden {

// The test scene. It draws the playfield chosen on the command line, after "--":
//
//   --game=<the game's folder> --playfield=<id> --view=<x>,<height>,<z>,<turn>,<tilt>
//   --textures=<a folder filled by neweden-textures>
//
// Without --textures, it looks for a folder "textures" next to the program.
//
// The view is where the camera starts, in the game's coordinates. Turn is in degrees clockwise from
// north, and tilt in degrees above the horizon.
//
// Its scene has to contain a PlayfieldTerrain "Terrain", a LiquidSurface "Liquids", a SeaSurface
// "Sea", a Camera3D "Camera", a Label "Interface/Message", which shows what is going on or what went
// wrong, and a ProgressBar "Interface/Progress".
class PlayfieldTest : public godot::Node3D
{
    GDCLASS(PlayfieldTest, godot::Node3D)

public:
    void _ready() override;
    void _process(double seconds) override;

protected:
    static void _bind_methods();

private:
    // These return what went wrong, or nothing.
    godot::String start();
    godot::String finish();

    void showProgress();
    void showEnd(const godot::String &error);

    std::int64_t m_playfield = 0;
    godot::PackedFloat64Array m_view;
    std::uint64_t m_startTime = 0;
    PlayfieldGround m_ground;
    std::vector<WaterTriangle> m_water;
    std::unique_ptr<GroundTiles> m_tiles; // only while loading
};

} // namespace neweden

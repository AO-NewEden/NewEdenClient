// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "ground_tiles.h"
#include "night_sky.h"
#include "object_textures.h"
#include "playfield_ground.h"
#include "playfield_objects.h"
#include "playfield_water.h"

#include <godot_cpp/classes/node3d.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace neweden {

// The test scene. It draws the playfield chosen on the command line, after "--":
//
//   --game=<the game's folder> --playfield=<id> --view=<x>,<height>,<z>,<turn>,<tilt>
//   --textures=<a folder filled by neweden-textures> --night
//
// Without --textures, it looks for a folder "textures" next to the program. With --night, the moons
// shine instead of the suns.
//
// The view is where the camera starts, in the game's coordinates. Turn is in degrees clockwise from
// north, and tilt in degrees above the horizon.
//
// Its scene has to contain a PlayfieldTerrain "Terrain", a LiquidSurface "Liquids", a SeaSurface
// "Sea", a PlayfieldObjects "Objects", a Camera3D "Camera", a Label "Interface/Message", which shows
// what is going on or what went wrong, and a ProgressBar "Interface/Progress". For the night it also
// needs a WorldEnvironment "WorldEnvironment", a Node3D "Suns" with the lights of the day, and a
// NightSky "Night".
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
    godot::String makeNight();

    void readObjects(const godot::String &gameFolder);
    void showProgress(const godot::String &what, std::size_t done, std::size_t count);
    void showEnd(const godot::String &error);

    std::int64_t m_playfield = 0;
    NightSky *m_night = nullptr; // only with --night
    godot::PackedFloat64Array m_view;
    std::uint64_t m_startTime = 0;
    std::shared_ptr<const ResourceDatabase> m_database;
    std::optional<TextureCache> m_textureCache;
    PlayfieldGround m_ground;
    std::vector<WaterTriangle> m_water;
    ObjectsToDraw m_objects;

    // Only while loading. The object textures start once the ground's are done, so that they don't
    // share the cores.
    std::unique_ptr<GroundTiles> m_tiles;
    std::unique_ptr<ObjectTextures> m_objectTextures;
    bool m_loading = false;
};

} // namespace neweden

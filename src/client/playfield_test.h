// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "fall_water.h"
#include "ground_tiles.h"
#include "object_look.h"
#include "object_textures.h"
#include "placed_water.h"
#include "playfield_ground.h"
#include "playfield_objects.h"
#include "playfield_water.h"
#include "river_grid.h"
#include "rubi_ka_sky.h"
#include "sea_map.h"
#include "sky_pictures.h"
#include "water_layout.h"

#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/texture2drd.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace neweden {

// The test scene. It draws the playfield chosen on the command line, after "--":
//
//   --game=<the game's folder> --playfield=<id> --view=<x>,<height>,<z>,<turn>,<tilt>
//   --textures=<a folder filled by neweden-textures> --time=<time> --time-speed=<number>
//   --cirrus=<from 0 to 1> --cirrus-kind=<bands or feathers> --storm=<from 0 to 1>
//   --aurora=<ribbons, curtains, fan, violet, crimson, or cycle for one after the other>
//   --fall-water=<particles that carry each waterfall's water>
//
// A playfield that was imported (see PlayfieldImporter) is shown as its scene is now, and needs no
// --game. Others are drawn from the game's own files.
//
// Without --textures, it looks for a folder "textures" next to the program. The sky follows the
// computer's clock, or starts at the time, see RubiKaSky::setTime(). It moves that many times as fast
// as in reality, and not at all with 0. The next three fix the weather of a desert, and the last one
// shows that aurora every night in the playfields that have them.
//
// The view is where the camera starts, in the game's coordinates. Turn is in degrees clockwise from
// north, and tilt in degrees above the horizon.
//
// Its scene has to contain a PlayfieldTerrain "Terrain", a LiquidSurface "Liquids", a SeaSurface
// "Sea", a PlayfieldObjects "Objects", a Camera3D "Camera", a Label "Interface/Message", which shows
// what is going on or what went wrong, a ProgressBar "Interface/Progress", a WorldEnvironment
// "WorldEnvironment", and a RubiKaSky "Sky".
class PlayfieldTest : public godot::Node3D
{
    GDCLASS(PlayfieldTest, godot::Node3D)

public:
    ~PlayfieldTest() override;

    void _ready() override;
    void _process(double seconds) override;

protected:
    static void _bind_methods();

private:
    struct Rivers
    {
        std::vector<RiverGrid> grids; // with the levels of the water once it runs
        RiverPicture picture;
    };

    // These return what went wrong, or nothing.
    godot::String start();
    godot::String startFromGame();
    godot::String takeScene();
    godot::String finish();

    // Whether all that was started is loaded. Shows how far it is, and starts what comes next. Sets
    // error if it can't go on.
    bool isLoaded(godot::String &error);

    // These return false and set error if they can't.
    bool startRivers(const PlacedWater &water, std::span<const PlacedModel> statics, const SeaMap &sea,
                     std::vector<WaterFall> &falls, Rivers &rivers, std::string &error);
    bool startFalls(const Rivers &rivers, std::vector<WaterFall> falls,
                    std::vector<FallFoot> &feet, std::string &error);

    void readObjects();
    bool hasSnow(std::uint32_t playfield) const;
    void showProgress(const godot::String &what, std::size_t done, std::size_t count);
    void showEnd(const godot::String &error);

    std::int64_t m_playfield = 0;
    RubiKaSky *m_sky = nullptr;
    PlayfieldObjects *m_shownObjects = nullptr; // once it's loaded
    std::vector<FallWater *> m_shownWaters; // each fall's, once it's loaded
    godot::PackedFloat64Array m_view;
    bool m_whiteChristmas = false; // snow lies outdoors, except where white_christmas.txt says
    std::uint32_t m_fallWater = 4000; // particles of simulated water on each fall
    godot::Ref<godot::Texture2DRD> m_riverTexture; // what all rivers draw their water into
    std::uint64_t m_startTime = 0;
    godot::String m_gameFolder; // empty if it isn't known
    godot::String m_installedTextures;

    // Only while loading
    bool m_loading = false;
    PlayfieldGround m_ground;
    std::vector<WaterTriangle> m_water; // the game's own; of an imported one, only lava and the sea
    std::optional<WaterLayout> m_layout; // the water placed in the playfield's scene, if it has one
    Scenery m_scenery;
    godot::Ref<godot::Image> m_stars; // see SkyPictures
    godot::Ref<godot::Image> m_moon;
    // An imported playfield
    bool m_opensScene = false;
    godot::Ref<godot::ShaderMaterial> m_groundMaterial;
    // One from the game's files. The object textures start once the ground's are done, so that they
    // don't share the cores.
    std::shared_ptr<const ResourceDatabase> m_database;
    std::optional<TextureCache> m_textureCache;
    ObjectsToDraw m_objects;
    std::unique_ptr<SkyPictures> m_skyPictures;
    std::unique_ptr<GroundTiles> m_tiles;
    std::unique_ptr<ObjectTextures> m_objectTextures;
};

} // namespace neweden

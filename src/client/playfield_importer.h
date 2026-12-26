// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "background_work.h"
#include "ground_tiles.h"
#include "name_table.h"
#include "object_look.h"
#include "playfield_ground.h"
#include "playfield_water.h"
#include "sky_pictures.h"
#include "water_layout.h"

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/resource.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace neweden {

class ResourceDatabase;

// Turns the ground, the placed objects and the water of an outdoor playfield into a Godot scene that
// can be edited, and that the client shows without the game's files. Then it closes the program. Start its scene with these options, after "--":
//
//   --game=<the game's folder> --playfield=<id>
//
// All that comes from the game goes into res://imported, and is replaced when it's imported again.
// res://playfields/<id>.tscn is the scene to edit, which contains that scenery and a first version of
// the water. It is only made if there is none, and never written to again, so that nobody's changes
// are lost.
class PlayfieldImporter : public godot::Node
{
    GDCLASS(PlayfieldImporter, godot::Node)

public:
    void _ready() override;
    void _process(double seconds) override;

protected:
    static void _bind_methods();

private:
    // These return what went wrong, or nothing.
    godot::String start();
    godot::String finish();
    godot::String readObjects(const godot::String &gameFolder);
    godot::String saveSky() const;
    godot::String saveGround();
    godot::String saveScenery();
    godot::String saveLook(const PlacedObject &object, const ObjectLook &look) const;
    godot::String makePlayfield() const;
    void addWater(godot::Node *root) const;

    void end(const godot::String &error);

    std::uint32_t m_playfield = 0;
    std::string m_name; // of the playfield
    std::shared_ptr<const ResourceDatabase> m_database;
    std::unique_ptr<SkyPictures> m_sky;
    PlayfieldGround m_ground;
    std::vector<WaterTriangle> m_liquids; // those that aren't placed as nodes: lava and the sea
    WaterLayout m_water; // empty if there's a scene to edit already
    ObjectsToDraw m_objects;
    std::vector<PlacedName> m_names; // of the objects
    std::vector<char> m_isMisplaced; // which of them game/changes takes away
    std::vector<BeforeWater> m_beforeWater; // of each of them, at the game's own water
    std::unique_ptr<GroundTiles> m_tiles;
    std::vector<std::string> m_problems; // for each of the objects' textures, why it can't be used
    std::unique_ptr<BackgroundWork> m_textures; // writes them; last, because it uses the others
};

} // namespace neweden

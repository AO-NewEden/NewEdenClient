// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "background_work.h"
#include "ground_tiles.h"
#include "import_files.h"
#include "model_changes.h"
#include "name_table.h"
#include "object_look.h"
#include "playfield_ground.h"
#include "playfield_water.h"
#include "sky_pictures.h"
#include "texture_cache.h"
#include "water_layout.h"

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/resource.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace neweden {

class ResourceDatabase;

// What all playfields that are imported in one run share.
struct ImportSource
{
    godot::String gameFolder;
    std::shared_ptr<const ResourceDatabase> database;
    std::optional<TextureCache> cache;
    ImportFiles files;
    NameTable names;
    ModelChanges changes;
    // The objects' textures that are written already, and why one can't be used, or nothing.
    std::map<std::uint32_t, std::string> textures;
};

// Turns the ground, the placed objects and the water of one outdoor playfield into a Godot scene that
// can be edited, and that the client shows without the game's files.
class PlayfieldImport
{
public:
    // The source has to stay for as long as this.
    PlayfieldImport(ImportSource &source, std::uint32_t playfield)
        : m_source(source), m_playfield(playfield)
    {
    }

    // These return what went wrong, or nothing. The first one reads the playfield, and starts
    // converting its textures in the background. The second one may be called once that is finished.
    godot::String start();
    bool isFinished() const { return m_tiles->isFinished() && m_textures->isFinished(); }
    godot::String finish();

private:
    godot::String readObjects();
    godot::String saveGround();
    godot::String saveScenery();
    godot::String saveLook(const PlacedObject &object, const ObjectLook &look) const;
    godot::String makePlayfield() const;
    void addWater(godot::Node *root) const;

    ImportSource &m_source;
    const std::uint32_t m_playfield;
    std::string m_name; // of the playfield
    PlayfieldGround m_ground;
    std::vector<WaterTriangle> m_liquids; // those that aren't placed as nodes: lava and the sea
    WaterLayout m_water; // empty if there's a scene to edit already
    ObjectsToDraw m_objects;
    std::vector<PlacedName> m_names; // of the objects
    std::vector<char> m_isMisplaced; // which of them game/changes takes away
    std::vector<BeforeWater> m_beforeWater; // of each of them, at the game's own water
    std::unique_ptr<GroundTiles> m_tiles;
    std::vector<std::uint32_t> m_newTextures; // those of the objects' that no other playfield had
    std::vector<std::string> m_problems; // for each of these, why it can't be used
    std::unique_ptr<BackgroundWork> m_textures; // writes them; last, because it uses the others
};

// Starts the importer when the client is given it: an exported client can't be started with another
// scene.
inline constexpr const char *ImportOption = "--import";
inline constexpr const char *ImporterScene = "res://import.tscn";

// Imports one outdoor playfield or all of them, and then closes the program. Start its scene with these
// options, after "--":
//
//   --game=<the game's folder> [--playfield=<id>]
//
// All that comes from the game goes into res://imported, and is replaced when it's imported again.
// res://playfields/<id>.tscn is the scene to edit, which contains that scenery and a first version of
// the water. It is only made if there is none, and never written to again, so that nobody's changes
// are lost. An exported client makes packages of these files instead (see ImportFiles).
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
    godot::String saveSky();

    std::vector<std::uint32_t> findPlayfields() const;
    void startNext();
    void finishCurrent(const godot::String &error);
    void giveUp(const godot::String &error);
    void end();

    ImportSource m_source;
    std::unique_ptr<SkyPictures> m_sky; // null once it's saved
    std::vector<std::uint32_t> m_playfields;
    std::size_t m_started = 0; // how many of these
    std::vector<std::uint32_t> m_failed;
    std::unique_ptr<PlayfieldImport> m_current;
};

} // namespace neweden

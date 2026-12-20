// SPDX-License-Identifier: GPL-3.0-only
#include "playfield_test.h"

#include "liquid_surface.h"
#include "playfield_terrain.h"
#include "resource_database.h"
#include "sea_map.h"
#include "sea_surface.h"
#include "texture_cache.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <filesystem>
#include <string>
#include <utility>

namespace neweden {

namespace {

constexpr std::int64_t NewlandDesert = 565;
constexpr float StartHeight = 40; // metres above the ground

godot::String text(const std::string &utf8)
{
    return godot::String::utf8(utf8.c_str());
}

std::filesystem::path toPath(const godot::String &path)
{
    return reinterpret_cast<const char8_t *>(path.utf8().get_data());
}

} // namespace

void PlayfieldTest::_bind_methods()
{
}

void PlayfieldTest::_ready()
{
    const godot::String error = load();
    if (error.is_empty())
        return;
    godot::UtilityFunctions::push_error(error);
    if (auto *message = get_node<godot::Label>("Interface/Message"))
        message->set_text(error);
}

// Returns what went wrong, or nothing.
godot::String PlayfieldTest::load()
{
    godot::String folder;
    std::int64_t playfield = NewlandDesert;
    godot::PackedFloat64Array view;
    for (const godot::String &argument : godot::OS::get_singleton()->get_cmdline_user_args()) {
        const godot::String value = argument.get_slice("=", 1);
        if (argument.begins_with("--game=")) {
            folder = argument.trim_prefix("--game=");
        } else if (argument.begins_with("--playfield=") && value.is_valid_int()) {
            playfield = value.to_int();
        } else if (argument.begins_with("--view=") && value.split_floats(",").size() == 5) {
            view = value.split_floats(",");
        } else {
            return godot::vformat("Unknown option: %s", argument);
        }
    }
    if (folder.is_empty())
        return "Start the client with: -- --game=<the folder of your Anarchy Online installation>";

    auto *terrain = get_node<PlayfieldTerrain>("Terrain");
    auto *liquids = get_node<LiquidSurface>("Liquids");
    auto *sea = get_node<SeaSurface>("Sea");
    auto *camera = get_node<godot::Camera3D>("Camera");
    if (!terrain || !liquids || !sea || !camera)
        return "The test scene is incomplete";

    const std::uint64_t start = godot::Time::get_singleton()->get_ticks_msec();
    std::string error;
    const auto database = ResourceDatabase::open(toPath(folder.path_join("cd_image/data/db")),
                                                 error);
    if (!database)
        return godot::vformat("Can't read the game's database: %s", text(error));
    if (playfield < 0 || playfield > UINT32_MAX)
        return godot::vformat("There is no playfield %d", playfield);

    const auto id = std::uint32_t(playfield);
    const auto groundRecord = database->read(RecordType::Ground, id, error);
    auto ground = groundRecord ? readPlayfieldGround(*groundRecord, error) : std::nullopt;
    const auto record = ground ? database->read(RecordType::Playfield, id, error) : std::nullopt;
    const auto water = record ? readPlayfieldWater(*record, error) : std::nullopt;
    if (!water)
        return godot::vformat("Can't read playfield %d: %s", playfield, text(error));

    const TextureCache textures(toPath(
            godot::OS::get_singleton()->get_cache_dir().path_join("NewEdenClient/textures")));
    textures.removeLeftovers();

    const float cellSize = ground->cellSize;
    if (!sea->load(findSea(*ground, *water), cellSize, error)
        || !liquids->load(*water, sea->map(), cellSize, error)
        || !terrain->load(*database, textures, std::move(*ground), error))
        return godot::vformat("Can't draw playfield %d: %s", playfield, text(error));

    if (view.is_empty()) {
        camera->set_position(terrain->middle() + godot::Vector3(0, StartHeight, 0));
    } else {
        camera->set_position(godot::Vector3(float(view[0]), float(view[1]), float(-view[2])));
        camera->set_rotation_degrees(godot::Vector3(float(view[4]), float(-view[3]), 0));
    }
    godot::UtilityFunctions::print(
            godot::vformat("Playfield %d loaded in %d ms", playfield,
                           godot::Time::get_singleton()->get_ticks_msec() - start));
    return {};
}

} // namespace neweden

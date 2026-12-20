// SPDX-License-Identifier: GPL-3.0-only
#include "playfield_test.h"

#include "liquid_surface.h"
#include "playfield_terrain.h"
#include "resource_database.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <filesystem>
#include <string>

namespace neweden {

namespace {

constexpr std::int64_t NewlandDesert = 565;
constexpr float StartHeight = 40; // metres above the ground

godot::String text(const std::string &utf8)
{
    return godot::String::utf8(utf8.c_str());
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
    for (const godot::String &argument : godot::OS::get_singleton()->get_cmdline_user_args()) {
        const godot::String value = argument.get_slice("=", 1);
        if (argument.begins_with("--game=")) {
            folder = argument.trim_prefix("--game=");
        } else if (argument.begins_with("--playfield=") && value.is_valid_int()) {
            playfield = value.to_int();
        } else {
            return godot::vformat("Unknown option: %s", argument);
        }
    }
    if (folder.is_empty())
        return "Start the client with: -- --game=<the folder of your Anarchy Online installation>";

    auto *terrain = get_node<PlayfieldTerrain>("Terrain");
    auto *liquids = get_node<LiquidSurface>("Liquids");
    auto *camera = get_node<godot::Camera3D>("Camera");
    if (!terrain || !liquids || !camera)
        return "The test scene is incomplete";

    const std::uint64_t start = godot::Time::get_singleton()->get_ticks_msec();
    const godot::CharString utf8 = folder.path_join("cd_image/data/db").utf8();
    const std::filesystem::path path(reinterpret_cast<const char8_t *>(utf8.get_data()));

    std::string error;
    const auto database = ResourceDatabase::open(path, error);
    if (!database)
        return godot::vformat("Can't read the game's database: %s", text(error));
    if (playfield < 0 || playfield > UINT32_MAX
        || !terrain->load(*database, std::uint32_t(playfield), error)
        || !liquids->load(*database, std::uint32_t(playfield), error))
        return godot::vformat("Can't draw playfield %d: %s", playfield, text(error));

    camera->set_position(terrain->middle() + godot::Vector3(0, StartHeight, 0));
    godot::UtilityFunctions::print(
            godot::vformat("Playfield %d loaded in %d ms", playfield,
                           godot::Time::get_singleton()->get_ticks_msec() - start));
    return {};
}

} // namespace neweden

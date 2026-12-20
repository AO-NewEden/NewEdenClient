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
#include <godot_cpp/classes/progress_bar.hpp>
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
    const godot::String error = start();
    if (m_tiles)
        showProgress();
    else
        showEnd(error);
}

void PlayfieldTest::_process(double)
{
    if (!m_tiles)
        return;
    if (!m_tiles->isFinished()) {
        showProgress();
        return;
    }
    const godot::String error = finish();
    m_tiles.reset();
    showEnd(error);
}

void PlayfieldTest::showProgress()
{
    const auto done = std::int64_t(m_tiles->done());
    const auto count = std::int64_t(m_tiles->count());
    if (auto *message = get_node<godot::Label>("Interface/Message"))
        message->set_text(godot::vformat("Preparing ground textures: %d of %d", done, count));
    if (auto *progress = get_node<godot::ProgressBar>("Interface/Progress")) {
        progress->set_max(double(count));
        progress->set_value(double(done));
        progress->show();
    }
}

void PlayfieldTest::showEnd(const godot::String &error)
{
    if (!error.is_empty())
        godot::UtilityFunctions::push_error(error);
    if (auto *message = get_node<godot::Label>("Interface/Message"))
        message->set_text(error);
    if (auto *progress = get_node<godot::ProgressBar>("Interface/Progress"))
        progress->hide();
    set_process(false);
}

// Reads the playfield, and starts loading its ground textures in the background.
godot::String PlayfieldTest::start()
{
    godot::String folder;
    godot::String installed;
    m_playfield = NewlandDesert;
    for (const godot::String &argument : godot::OS::get_singleton()->get_cmdline_user_args()) {
        const godot::String value = argument.get_slice("=", 1);
        if (argument.begins_with("--game=")) {
            folder = argument.trim_prefix("--game=");
        } else if (argument.begins_with("--textures=")) {
            installed = argument.trim_prefix("--textures=");
        } else if (argument.begins_with("--playfield=") && value.is_valid_int()) {
            m_playfield = value.to_int();
        } else if (argument.begins_with("--view=") && value.split_floats(",").size() == 5) {
            m_view = value.split_floats(",");
        } else {
            return godot::vformat("Unknown option: %s", argument);
        }
    }
    if (folder.is_empty())
        return "Start the client with: -- --game=<the folder of your Anarchy Online installation>";

    m_startTime = godot::Time::get_singleton()->get_ticks_msec();
    std::string error;
    const std::shared_ptr<const ResourceDatabase> database =
            ResourceDatabase::open(toPath(folder.path_join("cd_image/data/db")), error);
    if (!database)
        return godot::vformat("Can't read the game's database: %s", text(error));
    if (m_playfield < 0 || m_playfield > UINT32_MAX)
        return godot::vformat("There is no playfield %d", m_playfield);

    const auto id = std::uint32_t(m_playfield);
    const auto groundRecord = database->read(RecordType::Ground, id, error);
    auto ground = groundRecord ? readPlayfieldGround(*groundRecord, error) : std::nullopt;
    const auto record = ground ? database->read(RecordType::Playfield, id, error) : std::nullopt;
    auto water = record ? readPlayfieldWater(*record, error) : std::nullopt;
    if (!water)
        return godot::vformat("Can't read playfield %d: %s", m_playfield, text(error));
    m_ground = std::move(*ground);
    m_water = std::move(*water);

    const auto *system = godot::OS::get_singleton();
    if (installed.is_empty())
        installed = system->get_executable_path().get_base_dir().path_join("textures");
    TextureCache textures(toPath(system->get_cache_dir().path_join("NewEdenClient/textures")),
                          toPath(installed));
    textures.removeLeftovers();
    m_tiles = std::make_unique<GroundTiles>(database, std::move(textures), m_ground.tileTextures);
    return {};
}

// Draws the playfield, once its ground textures are ready.
godot::String PlayfieldTest::finish()
{
    auto *terrain = get_node<PlayfieldTerrain>("Terrain");
    auto *liquids = get_node<LiquidSurface>("Liquids");
    auto *sea = get_node<SeaSurface>("Sea");
    auto *camera = get_node<godot::Camera3D>("Camera");
    if (!terrain || !liquids || !sea || !camera)
        return "The test scene is incomplete";

    std::string error;
    const float cellSize = m_ground.cellSize;
    const auto textures = m_tiles->textures(error);
    if (!textures || !sea->load(findSea(m_ground, m_water), cellSize, error)
        || !liquids->load(m_water, sea->map(), cellSize, error)
        || !terrain->load(std::move(m_ground), *textures, error))
        return godot::vformat("Can't draw playfield %d: %s", m_playfield, text(error));

    if (m_view.is_empty()) {
        camera->set_position(terrain->middle() + godot::Vector3(0, StartHeight, 0));
    } else {
        camera->set_position(godot::Vector3(float(m_view[0]), float(m_view[1]), float(-m_view[2])));
        camera->set_rotation_degrees(godot::Vector3(float(m_view[4]), float(-m_view[3]), 0));
    }
    godot::UtilityFunctions::print(
            godot::vformat("Playfield %d loaded in %d ms", m_playfield,
                           godot::Time::get_singleton()->get_ticks_msec() - m_startTime));
    return {};
}

} // namespace neweden

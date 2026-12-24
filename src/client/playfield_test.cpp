// SPDX-License-Identifier: GPL-3.0-only
#include "playfield_test.h"

#include "biome.h"
#include "display_transform_effect.h"
#include "fall_water.h"
#include "fly_camera.h"
#include "liquid_shape.h"
#include "liquid_surface.h"
#include "misplaced.h"
#include "playfield_terrain.h"
#include "pool_shores.h"
#include "resource_database.h"
#include "river_grid.h"
#include "river_path.h"
#include "river_water.h"
#include "sea_map.h"
#include "sea_surface.h"
#include "sky_depth.h"
#include "snow_free.h"
#include "snowless.h"
#include "texture_cache.h"
#include "underwater_view.h"
#include "water_bodies.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/compositor.hpp>
#include <godot_cpp/classes/compositor_effect.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/progress_bar.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/world_environment.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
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

std::optional<AuroraKind> auroraKindNamed(const godot::String &name)
{
    constexpr std::array<const char *, AuroraKinds> Names{"ribbons", "curtains", "fan", "violet",
                                                          "crimson"};
    for (std::size_t i = 0; i < Names.size(); ++i) {
        if (name == godot::String(Names[i]))
            return AuroraKind(i);
    }
    return std::nullopt;
}

} // namespace

void PlayfieldTest::_bind_methods()
{
}

void PlayfieldTest::_ready()
{
    const godot::String error = start();
    m_loading = error.is_empty();
    if (!m_loading)
        showEnd(error);
}

void PlayfieldTest::_process(double)
{
    if (!m_loading) {
        m_shownObjects->setLamps(m_sky->lampLight());
        for (FallWater *water : m_shownWaters)
            water->setLight(m_sky->daylight(), m_sky->sunLight());
        return;
    }
    if (!m_tiles->isFinished()) {
        showProgress("ground textures", m_tiles->done(), m_tiles->count());
        return;
    }
    if (!m_objectTextures)
        m_objectTextures = std::make_unique<ObjectTextures>(m_database, *m_textureCache,
                                                            m_objects.textures);
    if (!m_objectTextures->isFinished()) {
        showProgress("object textures", m_objectTextures->done(), m_objectTextures->count());
        return;
    }
    if (!m_sky->isFinished()) {
        showProgress("the night sky", m_sky->done(), m_sky->count());
        return;
    }
    const godot::String error = finish();
    m_tiles.reset();
    m_objectTextures.reset();
    m_objects = {};
    m_loading = false;
    showEnd(error);
}

void PlayfieldTest::showProgress(const godot::String &what, std::size_t done, std::size_t count)
{
    if (auto *message = get_node<godot::Label>("Interface/Message"))
        message->set_text(godot::vformat("Preparing %s: %d of %d", what, std::int64_t(done),
                                         std::int64_t(count)));
    if (auto *progress = get_node<godot::ProgressBar>("Interface/Progress")) {
        progress->set_max(double(count));
        progress->set_value(double(done));
        progress->show();
    }
}

// Whether snow lies on the playfield. Without the list of playfields that have none, it lies
// nowhere, with a warning.
bool PlayfieldTest::hasSnow(std::uint32_t playfield) const
{
    if (!m_whiteChristmas)
        return false;
    const godot::String path = "res://white_christmas.txt";
    const godot::CharString lines = godot::FileAccess::get_file_as_string(path).utf8();
    std::string error;
    const auto snowless = readSnowless(lines.get_data(), error);
    if (!snowless) {
        godot::UtilityFunctions::push_warning(
                godot::vformat("%s isn't used, so no snow lies: %s", path, text(error)));
        return false;
    }
    return std::ranges::find(*snowless, playfield) == snowless->end();
}

// Objects are left out, with a warning, if their file can't be read.
void PlayfieldTest::readObjects(const godot::String &gameFolder)
{
    const std::filesystem::path path = toPath(
            gameFolder.path_join(godot::vformat("cd_image/data/statels/%d.pf", m_playfield)));
    std::ifstream file(path, std::ios::binary);
    const std::string contents{std::istreambuf_iterator<char>(file), {}};
    std::string error = "it can't be opened";
    auto objects = file ? readPlacedObjects(std::as_bytes(std::span(contents)), error)
                        : std::nullopt;
    if (!objects) {
        godot::UtilityFunctions::push_warning(
                godot::vformat("The objects of playfield %d can't be drawn: %s", m_playfield,
                               text(error)));
        return;
    }
    const godot::String changes = godot::vformat("res://changes/%d.txt", m_playfield);
    if (godot::FileAccess::file_exists(changes)) { // most playfields have none
        const godot::CharString lines = godot::FileAccess::get_file_as_string(changes).utf8();
        if (const auto misplaced = readMisplaced(lines.get_data(), error))
            removeMisplaced(*misplaced, objects->objects);
        else
            godot::UtilityFunctions::push_warning(
                    godot::vformat("%s isn't used: %s", changes, text(error)));
    }
    const godot::String modelChanges = "res://model_changes.txt";
    const godot::CharString modelLines = godot::FileAccess::get_file_as_string(modelChanges).utf8();
    auto modelChangeList = readModelChanges(modelLines.get_data(), error);
    if (!modelChangeList) {
        godot::UtilityFunctions::push_warning(
                godot::vformat("%s isn't used: %s", modelChanges, text(error)));
        modelChangeList.emplace();
    }
    m_objects = readObjectModels(*m_database, std::move(objects->objects), *modelChangeList);
}

void PlayfieldTest::showEnd(const godot::String &error)
{
    if (!error.is_empty())
        godot::UtilityFunctions::push_error(error);
    if (auto *message = get_node<godot::Label>("Interface/Message"))
        message->set_text(error);
    if (auto *progress = get_node<godot::ProgressBar>("Interface/Progress"))
        progress->hide();
    if (!error.is_empty())
        set_process(false);
}

// Reads the playfield, and starts loading its ground textures in the background.
godot::String PlayfieldTest::start()
{
    godot::String folder;
    godot::String installed;
    m_playfield = NewlandDesert;
    m_sky = get_node<RubiKaSky>("Sky");
    if (!m_sky)
        return "The test scene has no sky";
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
        } else if (argument.begins_with("--time=") && m_sky->setTime(value)) {
            continue;
        } else if (argument.begins_with("--time-speed=") && value.is_valid_float()) {
            m_sky->setSpeed(value.to_float());
        } else if (argument.begins_with("--cirrus=") && value.is_valid_float()) {
            m_sky->setCirrus(godot::Math::clamp(float(value.to_float()), 0.0f, 1.0f));
        } else if (argument == godot::String("--cirrus-kind=bands")) {
            m_sky->setCirrusKind(CirrusKind::Bands);
        } else if (argument == godot::String("--cirrus-kind=feathers")) {
            m_sky->setCirrusKind(CirrusKind::Feathers);
        } else if (argument.begins_with("--storm=") && value.is_valid_float()) {
            m_sky->setStorm(godot::Math::clamp(float(value.to_float()), 0.0f, 1.0f));
        } else if (argument.begins_with("--aurora=") && auroraKindNamed(value)) {
            m_sky->setAurora(*auroraKindNamed(value));
        } else if (argument == godot::String("--aurora=cycle")) {
            m_sky->cycleAurorae();
        } else if (argument == godot::String("--snow=1") || argument == godot::String("--snow=0")) {
            m_whiteChristmas = value == godot::String("1");
        } else if (argument.begins_with("--fall-water=") && value.is_valid_int()
                   && value.to_int() >= 0 && value.to_int() <= 1 << 22) {
            m_fallWater = std::uint32_t(value.to_int());
        } else if (argument.begins_with("--snowfall=") && value.is_valid_float()) {
            m_sky->setSnowfall(godot::Math::clamp(float(value.to_float()), 0.0f, 1.0f));
        } else {
            return godot::vformat("Unknown option: %s", argument);
        }
    }
    if (folder.is_empty())
        return "Start the client with: -- --game=<the folder of your Anarchy Online installation>";

    m_startTime = godot::Time::get_singleton()->get_ticks_msec();
    std::string error;
    m_database = ResourceDatabase::open(toPath(folder.path_join("cd_image/data/db")), error);
    const std::shared_ptr<const ResourceDatabase> &database = m_database;
    if (!database)
        return godot::vformat("Can't read the game's database: %s", text(error));
    if (m_playfield < 0 || m_playfield > UINT32_MAX)
        return godot::vformat("There is no playfield %d", m_playfield);
    m_sky->prepare(*database);

    const auto id = std::uint32_t(m_playfield);
    const auto groundRecord = database->read(RecordType::Ground, id, error);
    auto ground = groundRecord ? readPlayfieldGround(*groundRecord, error) : std::nullopt;
    const auto record = ground ? database->read(RecordType::Playfield, id, error) : std::nullopt;
    auto water = record ? readPlayfieldWater(*record, error) : std::nullopt;
    if (!water)
        return godot::vformat("Can't read playfield %d: %s", m_playfield, text(error));
    m_ground = std::move(*ground);
    m_water = std::move(*water);
    readObjects(folder);

    const auto *system = godot::OS::get_singleton();
    if (installed.is_empty())
        installed = system->get_executable_path().get_base_dir().path_join("textures");
    m_textureCache.emplace(toPath(system->get_cache_dir().path_join("NewEdenClient/textures")),
                           toPath(installed));
    m_textureCache->removeLeftovers();
    m_tiles = std::make_unique<GroundTiles>(database, *m_textureCache, m_ground.tileTextures);
    return {};
}

// Draws the playfield, once its ground textures are ready.
godot::String PlayfieldTest::finish()
{
    auto *terrain = get_node<PlayfieldTerrain>("Terrain");
    auto *liquids = get_node<LiquidSurface>("Liquids");
    auto *sea = get_node<SeaSurface>("Sea");
    auto *objects = get_node<PlayfieldObjects>("Objects");
    auto *camera = get_node<godot::Camera3D>("Camera");
    const auto *world = get_node<godot::WorldEnvironment>("WorldEnvironment");
    if (!terrain || !liquids || !sea || !objects || !camera || !world)
        return "The test scene is incomplete";
    // Only the player's view goes to the screen; the sky depth camera's data stays as it is.
    godot::Ref<godot::Compositor> compositor;
    compositor.instantiate();
    godot::TypedArray<godot::CompositorEffect> effects;
    effects.push_back(memnew(DisplayTransformEffect));
    compositor->set_compositor_effects(effects);
    camera->set_compositor(compositor);

    std::string error;
    const float cellSize = m_ground.cellSize;
    const auto id = std::uint32_t(m_playfield);
    const Biome biome = biomeOf(id);
    const auto textures = m_tiles->textures(error);
    std::vector<PlacedModel> statics;
    statics.reserve(m_objects.objects.size());
    for (const PlacedObject &object : m_objects.objects)
        statics.push_back({&m_objects.models.at(object.model), placementOf(object)});
    const SeaMap seaMap = isInland(id) ? SeaMap() : findSea(m_ground, m_water, statics);
    std::ranges::copy(fillPoolShores(m_ground, m_water, seaMap), std::back_inserter(m_water));
    markObjectsAtWater(m_objects.objects, m_objects.models, m_water, biome, seaMap);
    const SnowFreeMap snow = hasSnow(id) ? findSnowFree(m_ground, m_water, seaMap)
                                         : SnowFreeMap();
    // Water is a volume, from each body's level down to the ground: seen from inside it, all is
    // water.
    auto *underwater = memnew(UnderwaterView);
    add_child(underwater);
    const std::vector<WaterBody> bodies = findWaterBodies(markSteepWater(m_water), m_ground);
    if (!underwater->load(bodies, m_ground, id, error))
        return godot::vformat("Can't draw playfield %d: %s", m_playfield, text(error));
    // The rivers' water, simulated from the lakes they leave to where they fall. Not drawn yet.
    if (m_fallWater > 0) {
        const RiverNetwork network = findRiverNetwork(bodies, m_ground);
        for (const RiverGrid &grid : findRiverGrids(network, bodies, m_ground, 1, statics)) {
            auto *river = memnew(RiverWater);
            add_child(river);
            if (!river->load(godot::RenderingServer::get_singleton()->get_rendering_device(), grid,
                             error))
                return godot::vformat("Can't simulate the rivers' water: %s", text(error));
            // Before the first frame that shows it: the river has been running all along.
            godot::RenderingServer::get_singleton()->call_on_render_thread(
                    callable_mp(river, &RiverWater::settle));
        }
    }
    // Each fall's water, simulated and drawn into the lit scene, before the display transform.
    godot::TypedArray<godot::CompositorEffect> withWater;
    const std::size_t falls = m_fallWater > 0 ? FallWater::fallCount(m_water, m_ground) : 0;
    for (std::size_t which = 0; which < falls; ++which) {
        auto *fallWater = memnew(FallWater);
        add_child(fallWater);
        if (!fallWater->load(m_water, m_ground, id, which, m_fallWater, error))
            return godot::vformat("Can't simulate the falls' water: %s", text(error));
        m_shownWaters.push_back(fallWater);
        if (fallWater->surface().is_valid())
            withWater.push_back(fallWater->surface());
    }
    if (!withWater.is_empty()) {
        withWater.push_back(effects[0]);
        compositor->set_compositor_effects(withWater);
    }
    std::vector<FallSheetFrame> sheets;
    for (const FallWater *water : m_shownWaters)
        sheets.push_back(water->sheetFrame());
    if (!textures || !sea->load(seaMap, cellSize, error)
        || !liquids->load(m_water, m_ground, id, seaMap, sea->map(), hasSnow(id),
                           m_fallWater > 0, sheets, error)
        || !terrain->load(std::move(m_ground), *textures, error))
        return godot::vformat("Can't draw playfield %d: %s", m_playfield, text(error));
    // Each fall's sheet, cut into the planes above, is drawn as they are.
    for (FallWater *water : m_shownWaters)
        water->drawAsSheet(liquids->waterMaterial());
    const godot::Ref<godot::Texture2D> snowCover = createSnowTexture(snow);
    terrain->showSnow(snowCover);
    objects->load(m_objects, m_objectTextures->textures(), snowCover);
    if (snowCover.is_valid()) {
        auto *skyDepth = get_node<SkyDepth>("SkyDepth");
        if (!skyDepth)
            return "The test scene has no SkyDepth";
        camera->set_cull_mask_value(SkyDepth::SkyLayer, false);
        skyDepth->start(camera);
    }
    m_shownObjects = objects;
    m_sky->setWhiteChristmas(!snow.snow.empty());
    if (!m_sky->showIn(*world, id))
        return "The test scene's sky is incomplete";

    if (auto *flying = godot::Object::cast_to<FlyCamera>(camera))
        flying->setPlayfield(m_playfield, m_sky);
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

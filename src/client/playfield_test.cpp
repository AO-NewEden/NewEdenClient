// SPDX-License-Identifier: GPL-3.0-only
#include "playfield_test.h"

#include "biome.h"
#include "display_transform_effect.h"
#include "fall_lip.h"
#include "fall_water.h"
#include "fly_camera.h"
#include "liquid_shape.h"
#include "liquid_surface.h"
#include "misplaced.h"
#include "playfield_terrain.h"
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
#include "water_mesh.h"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/compositor.hpp>
#include <godot_cpp/classes/compositor_effect.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/progress_bar.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/world_environment.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <numeric>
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

// Whether the river's water stands at the top of a fall, in its middle.
bool isWetAt(const RiverGrid &grid, const FallGuide &fall)
{
    const float along = fall.profile.front()[0];
    const float across = (fall.widths.front().left + fall.widths.front().right) / 2;
    const float column = (fall.way[0] * along - fall.way[1] * across - grid.x) / grid.cellSize;
    const float row = (fall.way[1] * along + fall.way[0] * across - grid.z) / grid.cellSize;
    if (column < 0 || row < 0 || column >= float(grid.columns) || row >= float(grid.rows))
        return false;
    const std::size_t cell = grid.index(std::uint32_t(column), std::uint32_t(row));
    return grid.levels[cell] > grid.ground[cell]; // not if it's dry, which is no number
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
                   && value.to_int() >= 1 && value.to_int() <= 1 << 22) {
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

PlayfieldTest::~PlayfieldTest()
{
    if (m_riverTexture.is_null())
        return;
    const godot::RID picture = m_riverTexture->get_texture_rd_rid();
    m_riverTexture->set_texture_rd_rid({});
    godot::RenderingServer::get_singleton()->get_rendering_device()->free_rid(picture);
}

// Simulates the rivers' water, from the lakes they leave to where they fall.
bool PlayfieldTest::startRivers(std::span<const WaterBody> bodies,
                                std::span<const PlacedModel> statics, Rivers &rivers,
                                std::string &error)
{
    // Cells of 1 metre, or as many times that as keeps all of them together to about this many.
    constexpr std::size_t MostCells = 600'000;
    constexpr float Coarsest = 4; // metres
    const RiverNetwork network = findRiverNetwork(bodies, m_ground);
    const float coarsest = std::min(Coarsest, m_ground.cellSize);
    std::size_t cells = 0;
    for (const RiverGrid &grid : findRiverGrids(network, bodies, m_ground, coarsest))
        cells += grid.ground.size();
    if (cells == 0)
        return true;
    float size = coarsest;
    while (size / 2 >= 1 && cells * 4 <= MostCells) {
        size /= 2;
        cells *= 4;
    }
    rivers.grids = findRiverGrids(network, bodies, m_ground, size, statics);

    auto *server = godot::RenderingServer::get_singleton();
    godot::RenderingDevice *device = server->get_rendering_device();
    if (!device) {
        error = "it needs the Forward+ or Mobile renderer";
        return false;
    }
    const RiverAtlas atlas = placeRivers(rivers.grids);
    godot::Ref<godot::RDTextureFormat> format;
    format.instantiate();
    format->set_format(godot::RenderingDevice::DATA_FORMAT_R32G32B32A32_SFLOAT);
    format->set_width(atlas.width);
    format->set_height(atlas.height);
    format->set_usage_bits(godot::RenderingDevice::TEXTURE_USAGE_STORAGE_BIT
                           | godot::RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT);
    godot::Ref<godot::RDTextureView> view;
    view.instantiate();
    godot::PackedFloat32Array dry;
    dry.resize(std::int64_t(atlas.width) * atlas.height * 4);
    dry.fill(-1);
    godot::TypedArray<godot::PackedByteArray> data;
    data.push_back(dry.to_byte_array());
    const godot::RID picture = device->texture_create(format, view, data);
    if (!picture.is_valid()) {
        error = "the picture of it can't be made";
        return false;
    }
    m_riverTexture.instantiate();
    m_riverTexture->set_texture_rd_rid(picture);
    rivers.picture.texture = m_riverTexture;
    rivers.picture.cellSize = size;

    std::vector<RiverWater *> waters;
    for (std::size_t i = 0; i < rivers.grids.size(); ++i) {
        const RiverGrid &grid = rivers.grids[i];
        auto *river = memnew(RiverWater);
        add_child(river);
        if (!river->load(device, grid, picture, atlas.places[i], error))
            return false;
        waters.push_back(river);
        rivers.picture.places.push_back({grid.x, grid.z, atlas.places[i][0], atlas.places[i][1]});
    }
    // Before the first frame that shows them: the rivers have been running all along. The small ones
    // first, which are soon at rest, so that the largest get the time that's left.
    constexpr double LongestWait = 5; // seconds, for all of them
    std::vector<std::size_t> order(waters.size());
    std::iota(order.begin(), order.end(), std::size_t(0));
    std::ranges::sort(order, {}, [&](std::size_t i) { return rivers.grids[i].ground.size(); });
    rivers.water.resize(waters.size());
    const auto started = std::chrono::steady_clock::now();
    for (const std::size_t i : order) {
        const std::chrono::duration<double> waited = std::chrono::steady_clock::now() - started;
        server->call_on_render_thread(
                callable_mp(waters[i], &RiverWater::settle).bind(LongestWait - waited.count()));
        rivers.water[i] = waters[i]->cells();
        setLevels(rivers.grids[i], rivers.water[i]);
    }
    return true;
}

// Simulates each fall's water, from the edge that a river comes to, if one does.
bool PlayfieldTest::startFalls(const Rivers &rivers, std::vector<FallFoot> &feet,
                               std::string &error)
{
    // Metres that water runs down as a river, no higher than findRiverNetwork() lets it.
    constexpr float RunsDown = 3;
    std::vector<WaterFall> falls = FallWater::findFalls(m_water, m_ground);
    std::erase_if(falls, [&](WaterFall &fall) {
        const FallGuide game = fall.guide;
        const float height = game.profile.front()[1] - game.profile.back()[1];
        bool isRiver = false;
        for (std::size_t i = 0; i < rivers.grids.size() && fall.grid < 0 && !isRiver; ++i) {
            if (height < RunsDown) {
                isRiver = isWetAt(rivers.grids[i], game);
            } else if (const auto lip = findFallLip(game, rivers.grids[i], rivers.water[i])) {
                fall.guide = fallFrom(game, *lip);
                fall.grid = std::int32_t(i);
                fall.flow = lip->flow;
            }
        }
        if (fall.guide.poolLevel) {
            const auto &way = fall.guide.way;
            const float along = fall.guide.profile.back()[0], level = *fall.guide.poolLevel;
            const auto at = [&](float across) {
                return std::array<float, 3>{way[0] * along - way[1] * across, level,
                                            way[1] * along + way[0] * across};
            };
            feet.push_back({at(fall.guide.widths.back().left), at(fall.guide.widths.back().right),
                            way, height, level});
        }
        return isRiver;
    });
    if (falls.empty())
        return true;
    const std::shared_ptr<const FallKernels> kernels = FallKernels::create(m_ground, error);
    if (!kernels)
        return false;
    constexpr double LongestWait = 3; // seconds, for all of them, that each has an even share of
    const auto started = std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < falls.size(); ++i) {
        auto *water = memnew(FallWater);
        add_child(water);
        const std::chrono::duration<double> waited = std::chrono::steady_clock::now() - started;
        const double share = (LongestWait - waited.count()) / double(falls.size() - i);
        if (!water->load(falls[i], kernels, std::uint32_t(m_playfield), m_fallWater, share, error))
            return false;
        m_shownWaters.push_back(water);
    }
    return true;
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
    // Water is a volume, from each body's level down to the ground. The game's planes only tell where
    // the bodies are, and how high they stand.
    const std::vector<WaterBody> bodies = findWaterBodies(markSteepWater(m_water), m_ground);
    markObjectsAtWater(m_objects.objects, m_objects.models, m_water, biome, seaMap);
    // Seen from inside a body of water, all is water.
    auto *underwater = memnew(UnderwaterView);
    add_child(underwater);
    if (!underwater->load(bodies, m_ground, id, error))
        return godot::vformat("Can't draw playfield %d: %s", m_playfield, text(error));
    Rivers rivers;
    if (!startRivers(bodies, statics, rivers, error))
        return godot::vformat("Can't simulate the rivers' water: %s", text(error));
    std::vector<FallFoot> feet;
    if (!startFalls(rivers, feet, error))
        return godot::vformat("Can't simulate the falls' water: %s", text(error));
    // Each fall's water is drawn into the lit scene, before the display transform.
    godot::TypedArray<godot::CompositorEffect> withWater;
    std::vector<WaterCut> cuts;
    for (const FallWater *water : m_shownWaters) {
        withWater.push_back(water->surface());
        cuts.push_back(water->cut());
    }
    if (!withWater.is_empty()) {
        withWater.push_back(effects[0]);
        compositor->set_compositor_effects(withWater);
    }
    // The lakes and rivers are one surface, which ends where the falls' own begin.
    const WaterMesh mesh = buildWaterMesh(bodies, m_ground, rivers.grids, seaMap, cuts);
    SnowFreeMap snow;
    if (hasSnow(id)) {
        std::vector<WaterTriangle> shown = trianglesOf(mesh);
        std::ranges::copy_if(m_water, std::back_inserter(shown), [](const WaterTriangle &one) {
            return (one.type & 1u) || one.type == StillLiquid::Lava;
        });
        snow = findSnowFree(m_ground, shown, seaMap);
    }
    if (!textures || !sea->load(seaMap, cellSize, error)
        || !liquids->load(mesh, rivers.picture, feet, m_water, m_ground, id, seaMap, sea->map(),
                          hasSnow(id), error)
        || !terrain->load(std::move(m_ground), *textures, error))
        return godot::vformat("Can't draw playfield %d: %s", m_playfield, text(error));
    for (std::size_t i = 0; i < m_shownWaters.size(); ++i)
        m_shownWaters[i]->drawAsSheet(cuts[i], mesh, rivers.picture, liquids->waterMaterial());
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

// SPDX-License-Identifier: GPL-3.0-only
#include "playfield_test.h"

#include "biome.h"
#include "display_transform_effect.h"
#include "fall_lip.h"
#include "fall_water.h"
#include "fly_camera.h"
#include "import_files.h"
#include "liquid_shape.h"
#include "liquid_surface.h"
#include "misplaced.h"
#include "placed_water.h"
#include "playfield_importer.h"
#include "playfield_scene.h"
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
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/progress_bar.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/world_environment.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <numeric>
#include <span>
#include <string>
#include <utility>

namespace neweden {

namespace {

constexpr std::int64_t NewlandDesert = 565;
constexpr float StartHeight = 40; // metres above the ground
// Metres that water runs down as a river, no higher than findRiverNetwork() lets it.
constexpr float RunsDown = 3;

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

float heightOf(const FallGuide &fall)
{
    return fall.profile.front()[1] - fall.profile.back()[1];
}

// Whether it falls, rather than runs down as a river does. A placed fall does, however low.
bool isFalling(const WaterFall &fall)
{
    return fall.grid >= 0 || !fall.flow.empty() || heightOf(fall.guide) >= RunsDown;
}

// The falls as they are placed, each with the flow that it states. It's shared out over the lip by how
// deep the water stands there.
std::vector<WaterFall> fallsOf(const PlacedWater &water, const PlayfieldGround &ground)
{
    std::vector<WaterFall> falls;
    for (const PlacedWater::Fall &one : water.falls) {
        WaterFall fall{one.kind, one.guide};
        if (one.flow > 0) {
            fall.flow = standingFlow(one.guide, ground);
            const double standing = dischargeOf(fall.flow);
            for (LipFlow &strip : fall.flow)
                strip.along *= float(one.flow / standing);
        }
        falls.push_back(std::move(fall));
    }
    return falls;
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
    if (godot::OS::get_singleton()->get_cmdline_user_args().has(ImportOption)) {
        // Not before the tree has finished with this scene.
        set_process(false);
        get_tree()->call_deferred("change_scene_to_file", ImporterScene);
        return;
    }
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
    godot::String error;
    if (!isLoaded(error) && error.is_empty())
        return;
    if (error.is_empty())
        error = finish();
    m_tiles.reset();
    m_objectTextures.reset();
    m_skyPictures.reset();
    m_groundMaterial.unref();
    m_stars.unref();
    m_moon.unref();
    m_objects = {};
    m_scenery = {};
    m_loading = false;
    showEnd(error);
}

bool PlayfieldTest::isLoaded(godot::String &error)
{
    if (m_opensScene) {
        using Loader = godot::ResourceLoader;
        godot::Array progress;
        if (Loader::get_singleton()->load_threaded_get_status(
                    playfieldScene(std::uint32_t(m_playfield)), progress)
            == Loader::THREAD_LOAD_IN_PROGRESS) {
            showProgress("the playfield", std::size_t(float(progress[0]) * 100), 100);
            return false;
        }
        m_opensScene = false;
        const godot::String problem = takeScene();
        if (problem.is_empty())
            return true;
        if (m_gameFolder.is_empty()) {
            error = problem;
            return false;
        }
        godot::UtilityFunctions::push_warning(problem
                                              + godot::String(" It's drawn from the game's files."));
        error = startFromGame();
        return false;
    }
    if (!m_tiles)
        return true;
    if (!m_tiles->isFinished()) {
        showProgress("ground textures", m_tiles->done(), m_tiles->count());
        return false;
    }
    if (!m_objectTextures)
        m_objectTextures = std::make_unique<ObjectTextures>(m_database, *m_textureCache,
                                                            m_objects.textures);
    if (!m_objectTextures->isFinished()) {
        showProgress("object textures", m_objectTextures->done(), m_objectTextures->count());
        return false;
    }
    if (!m_skyPictures->isFinished()) {
        showProgress("the night sky", m_skyPictures->done(), m_skyPictures->count());
        return false;
    }
    m_scenery = createScenery(m_objects, m_objectTextures->textures());
    m_stars = m_skyPictures->stars();
    m_moon = m_skyPictures->moon();
    return true;
}

// Takes what the imported playfield's scene holds, once that is loaded.
godot::String PlayfieldTest::takeScene()
{
    auto *loader = godot::ResourceLoader::get_singleton();
    const auto id = std::uint32_t(m_playfield);
    godot::String error;
    auto scene = openPlayfield(loader->load_threaded_get(playfieldScene(id)), error);
    if (!scene)
        return godot::vformat("Playfield %d can't be shown as it was imported: %s.", m_playfield,
                              error);
    m_ground = std::move(scene->ground);
    m_groundMaterial = scene->groundMaterial;
    m_water = std::move(scene->liquids);
    m_layout = std::move(scene->water);
    m_scenery = std::move(scene->scenery);
    add_child(scene->rest);
    for (const auto &[picture, path] : {std::pair(&m_stars, SkyStars), std::pair(&m_moon, SkyMoon)}) {
        if (loader->exists(path))
            *picture = loader->load(path);
        if (picture->is_null())
            godot::UtilityFunctions::push_warning(
                    godot::vformat("%s is missing from the sky. Import a playfield again.", path));
    }
    return {};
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
void PlayfieldTest::readObjects()
{
    const std::filesystem::path path = toPath(
            m_gameFolder.path_join(godot::vformat("cd_image/data/statels/%d.pf", m_playfield)));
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

// Reads the options, and starts loading the playfield in the background.
godot::String PlayfieldTest::start()
{
    m_playfield = NewlandDesert;
    m_sky = get_node<RubiKaSky>("Sky");
    if (!m_sky)
        return "The test scene has no sky";
    for (const godot::String &argument : godot::OS::get_singleton()->get_cmdline_user_args()) {
        const godot::String value = argument.get_slice("=", 1);
        if (argument.begins_with("--game=")) {
            m_gameFolder = argument.trim_prefix("--game=");
        } else if (argument.begins_with("--textures=")) {
            m_installedTextures = argument.trim_prefix("--textures=");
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
    if (m_playfield < 0 || m_playfield > UINT32_MAX)
        return godot::vformat("There is no playfield %d", m_playfield);

    m_startTime = godot::Time::get_singleton()->get_ticks_msec();
    const auto id = std::uint32_t(m_playfield);
    addPackages(id);
    // In one thread, as Godot 4.7 leaks an object for many of the files when it uses several.
    m_opensScene = isImported(id)
            && godot::ResourceLoader::get_singleton()->load_threaded_request(
                       playfieldScene(id), "PackedScene", false)
                    == godot::OK;
    return m_opensScene ? godot::String() : startFromGame();
}

// Reads the playfield from the game's files, and starts loading its ground textures.
godot::String PlayfieldTest::startFromGame()
{
    if (m_gameFolder.is_empty())
        return "Start the client with: -- --game=<the folder of your Anarchy Online installation>";
    std::string error;
    m_database = ResourceDatabase::open(toPath(m_gameFolder.path_join("cd_image/data/db")), error);
    const std::shared_ptr<const ResourceDatabase> &database = m_database;
    if (!database)
        return godot::vformat("Can't read the game's database: %s", text(error));
    m_skyPictures = std::make_unique<SkyPictures>(*database);

    const auto id = std::uint32_t(m_playfield);
    const auto groundRecord = database->read(RecordType::Ground, id, error);
    auto ground = groundRecord ? readPlayfieldGround(*groundRecord, error) : std::nullopt;
    const auto record = ground ? database->read(RecordType::Playfield, id, error) : std::nullopt;
    auto water = record ? readPlayfieldWater(*record, error) : std::nullopt;
    if (!water)
        return godot::vformat("Can't read playfield %d: %s", m_playfield, text(error));
    m_ground = std::move(*ground);
    m_water = std::move(*water);
    m_layout = readPlacedWater(id);
    readObjects();

    const auto *system = godot::OS::get_singleton();
    if (m_installedTextures.is_empty())
        m_installedTextures = system->get_executable_path().get_base_dir().path_join("textures");
    m_textureCache.emplace(toPath(system->get_cache_dir().path_join("NewEdenClient/textures")),
                           toPath(m_installedTextures));
    m_textureCache->removeLeftovers();
    m_tiles = std::make_unique<GroundTiles>(database, *m_textureCache, m_ground.tileTextures);
    return {};
}

// The picture of what stands in the rivers' water, or null if nothing does. Without it, as where it
// would be larger than the graphics card can have, they only foam as far as they are simulated.
static godot::Ref<godot::Texture2D> createStanding(std::span<const RiverGrid> grids,
                                                   const RiverAtlas &atlas, std::uint64_t largest)
{
    constexpr std::uint32_t Parts = RiverGrid::Parts;
    const std::uint64_t width = std::uint64_t(atlas.width) * Parts;
    const std::uint64_t height = std::uint64_t(atlas.height) * Parts;
    if (width > largest || height > largest
        || std::ranges::all_of(grids, [](const RiverGrid &grid) { return grid.standing.empty(); }))
        return {};
    godot::PackedByteArray texels;
    texels.resize(std::int64_t(width * height));
    texels.fill(0);
    for (std::size_t i = 0; i < grids.size(); ++i) {
        const RiverGrid &grid = grids[i];
        const std::size_t across = std::size_t(grid.columns) * Parts;
        for (std::size_t row = 0; row * across < grid.standing.size(); ++row) {
            const std::size_t to = (std::size_t(atlas.places[i][1]) * Parts + row) * width
                    + std::size_t(atlas.places[i][0]) * Parts;
            std::copy_n(grid.standing.data() + row * across, across, texels.ptrw() + to);
        }
    }
    return godot::ImageTexture::create_from_image(godot::Image::create_from_data(
            std::int32_t(width), std::int32_t(height), false, godot::Image::FORMAT_R8, texels));
}

PlayfieldTest::~PlayfieldTest()
{
    if (m_riverTexture.is_null())
        return;
    const godot::RID picture = m_riverTexture->get_texture_rd_rid();
    m_riverTexture->set_texture_rd_rid({});
    godot::RenderingServer::get_singleton()->get_rendering_device()->free_rid(picture);
}

// Simulates the rivers' water, from the lakes they leave to where they fall. The falls then start
// from the edges that a river comes to.
bool PlayfieldTest::startRivers(const PlacedWater &water, std::span<const PlacedModel> statics,
                                const SeaMap &sea, std::vector<WaterFall> &falls, Rivers &rivers,
                                std::string &error)
{
    const std::vector<WaterBody> &bodies = water.bodies;
    const RiverNetwork &network = water.network;
    // The falls that stir the lake they land in. The sea has waves of its own instead.
    std::vector<FallGuide> landing;
    for (const WaterFall &fall : falls) {
        const FallGuide &guide = fall.guide;
        const float along = guide.profile.back()[0];
        const float across = (guide.widths.back().left + guide.widths.back().right) / 2;
        if (isFalling(fall)
            && !sea.isNear(guide.way[0] * along - guide.way[1] * across,
                           guide.way[1] * along + guide.way[0] * across, 0))
            landing.push_back(guide);
    }
    // Cells of 1 metre, but coarser ones for the largest rivers until all of them together are no
    // more than about this many.
    constexpr std::size_t MostCells = 600'000;
    constexpr float Coarsest = 4; // metres
    const float coarsest = std::min(Coarsest, m_ground.cellSize);
    float finest = coarsest;
    int finer = 0; // how many times the coarsest cells are halved
    while (finest / 2 >= 1) {
        finest /= 2;
        ++finer;
    }
    struct Size
    {
        std::size_t body = 0;
        std::size_t cells = 0;
        int coarser = 0; // how many times the finest cells are doubled
    };
    std::vector<Size> sizes;
    std::size_t cells = 0;
    for (const RiverGrid &grid : findRiverGrids(network, bodies, m_ground, coarsest, {}, landing)) {
        sizes.push_back({grid.body, grid.ground.size() << (2 * finer), 0});
        cells += sizes.back().cells;
    }
    if (sizes.empty())
        return true;
    while (cells > MostCells) {
        Size *largest = nullptr;
        for (Size &size : sizes) {
            if (size.coarser < finer && (!largest || size.cells > largest->cells))
                largest = &size;
        }
        if (!largest)
            break;
        cells -= largest->cells - largest->cells / 4;
        largest->cells /= 4;
        ++largest->coarser;
    }
    std::vector<float> cellSizes(bodies.size(), finest);
    for (const Size &size : sizes)
        cellSizes[size.body] = std::ldexp(finest, size.coarser);
    rivers.grids = findRiverGrids(network, bodies, m_ground, cellSizes, statics, landing);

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
    rivers.picture.cellSize = finest;
    rivers.picture.standing = createStanding(
            rivers.grids, atlas,
            device->limit_get(godot::RenderingDevice::LIMIT_MAX_TEXTURE_SIZE_2D));

    std::size_t left = 0; // cells of the rivers that aren't running yet
    for (std::size_t i = 0; i < rivers.grids.size(); ++i) {
        const RiverGrid &grid = rivers.grids[i];
        rivers.picture.places.push_back(
                {grid.x, grid.z, atlas.places[i][0], atlas.places[i][1], sizes[i].coarser});
        left += grid.ground.size();
    }
    // Before the first frame that shows them: the rivers have been running all along. The highest
    // first, as what falls from it runs on in those below. Each has a share of the time by its size,
    // and of what those before it left.
    constexpr double LongestWait = 5; // seconds, for all of them
    std::vector<std::size_t> order(rivers.grids.size());
    std::iota(order.begin(), order.end(), std::size_t(0));
    std::ranges::sort(order, std::greater(),
                      [&](std::size_t i) { return bodies[rivers.grids[i].body].highest; });
    const auto started = std::chrono::steady_clock::now();
    for (const std::size_t i : order) {
        RiverGrid &grid = rivers.grids[i];
        // Into a lake with no way out also what comes from water that isn't simulated. All that is,
        // and higher, has run by now.
        if (grid.isClosed) {
            for (const WaterFall &fall : falls) {
                if (fall.grid < 0 && isFalling(fall))
                    pourFall(grid, fall.guide,
                             dischargeOf(fall.flow.empty()
                                                 ? standingFlow(widenedLip(fall.guide, m_ground), m_ground)
                                                 : fall.flow));
            }
        }
        auto *river = memnew(RiverWater);
        add_child(river);
        if (!river->load(device, grid, picture, atlas.places[i], error))
            return false;
        const std::chrono::duration<double> waited = std::chrono::steady_clock::now() - started;
        const double share = double(grid.ground.size()) / double(left);
        left -= grid.ground.size();
        server->call_on_render_thread(callable_mp(river, &RiverWater::settle)
                                              .bind((LongestWait - waited.count()) * share));
        const std::vector<ShallowWater::Cell> running = river->cells();
        setLevels(grid, running);
        for (WaterFall &fall : falls) {
            if (grid.isClosed || fall.grid >= 0 || !isFalling(fall))
                continue;
            const auto lip = findFallLip(fall.guide, grid, running);
            if (!lip)
                continue;
            fall.guide = fallFrom(fall.guide, *lip);
            fall.grid = std::int32_t(i);
            fall.flow = lip->flow;
            for (RiverGrid &below : rivers.grids) {
                if (&below != &grid && pourFall(below, fall.guide, dischargeOf(fall.flow)))
                    break;
            }
        }
    }
    return true;
}

// Simulates the water of each fall that isn't a river's after all.
bool PlayfieldTest::startFalls(const Rivers &rivers, std::vector<WaterFall> falls,
                               std::vector<FallFoot> &feet, std::string &error)
{
    // What comes down from a river lands in the water that runs below, however high that stands now.
    std::vector<WaterFall> kept;
    for (WaterFall &fall : falls) {
        std::optional<PoolLevel> pool;
        for (std::size_t i = 0; i < rivers.grids.size() && fall.grid >= 0 && !pool; ++i) {
            if (std::int32_t(i) != fall.grid)
                pool = poolUnder(rivers.grids[i], fall.guide);
        }
        if (pool)
            fall.guide.poolLevel = pool->average;
        const float height = heightOf(fall.guide);
        const bool isRiver = !isFalling(fall)
                && std::ranges::any_of(rivers.grids, [&](const RiverGrid &grid) {
                       return isWetAt(grid, fall.guide);
                   });
        if (fall.guide.poolLevel) {
            const auto &way = fall.guide.way;
            // The mist rises from the highest of it: lower down the water would cut through it.
            const float along = fall.guide.profile.back()[0];
            const float level = pool ? pool->highest : *fall.guide.poolLevel;
            const auto at = [&](float across) {
                return std::array<float, 3>{way[0] * along - way[1] * across, level,
                                            way[1] * along + way[0] * across};
            };
            feet.push_back({at(fall.guide.widths.back().left), at(fall.guide.widths.back().right),
                            way, height, level});
        }
        if (!isRiver)
            kept.push_back(std::move(fall));
    }
    falls = std::move(kept);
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

// Draws the playfield, once all of it is loaded.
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
    objects->addLamps(m_scenery.lamps);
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
    std::vector<PlacedModel> statics;
    statics.reserve(m_scenery.objects.size());
    for (const LaidObject &object : m_scenery.objects)
        statics.push_back({m_scenery.looks[object.look].shape.get(), object.placement});
    const SeaMap seaMap = isInland(id) ? SeaMap() : findSea(m_ground, m_water, statics);
    // Water is a volume, from each body's level down to the ground. Where it is, how high it stands and
    // which way it runs comes from the playfield's scene.
    PlacedWater placed;
    std::vector<WaterFall> falls;
    if (m_layout) {
        placed = placeWater(*m_layout, m_ground);
        falls = fallsOf(placed, m_ground);
        // Lava isn't placed in scenes yet.
        std::erase_if(m_water, [](const WaterTriangle &one) {
            return (one.type & ~1u) != StillLiquid::Lava;
        });
        std::ranges::copy(trianglesOf(placed, m_ground), std::back_inserter(m_water));
    } else {
        placed.bodies = findWaterBodies(markSteepWater(m_water), m_ground);
        placed.network = findRiverNetwork(placed.bodies, m_ground);
        falls = FallWater::findFalls(m_water, m_ground);
    }
    const std::vector<WaterBody> &bodies = placed.bodies;
    const std::vector<BeforeWater> atWater =
            findObjectsAtWater(statics, m_water, biomeOf(id), seaMap);
    for (std::size_t i = 0; i < atWater.size(); ++i) {
        BeforeWater &marked = m_scenery.objects[i].beforeWater; // as the scene says
        if (atWater[i] == BeforeWater::Only || marked == BeforeWater::No)
            marked = atWater[i];
    }
    // Seen from inside a body of water, all is water.
    auto *underwater = memnew(UnderwaterView);
    add_child(underwater);
    if (!underwater->load(bodies, m_ground, id, error))
        return godot::vformat("Can't draw playfield %d: %s", m_playfield, text(error));
    Rivers rivers;
    if (!startRivers(placed, statics, seaMap, falls, rivers, error))
        return godot::vformat("Can't simulate the rivers' water: %s", text(error));
    std::vector<FallFoot> feet;
    if (!startFalls(rivers, std::move(falls), feet, error))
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
    if (!sea->load(seaMap, cellSize, error)
        || !liquids->load(mesh, rivers.picture, feet, m_water, m_ground, id, seaMap, sea->map(),
                          hasSnow(id), error))
        return godot::vformat("Can't draw playfield %d: %s", m_playfield, text(error));
    if (m_tiles) {
        const auto textures = m_tiles->textures(error);
        if (!textures || !terrain->load(std::move(m_ground), *textures, error))
            return godot::vformat("Can't draw playfield %d: %s", m_playfield, text(error));
    } else {
        terrain->use(std::move(m_ground), m_groundMaterial);
    }
    for (std::size_t i = 0; i < m_shownWaters.size(); ++i)
        m_shownWaters[i]->drawAsSheet(cuts[i], mesh, rivers.picture, liquids->waterMaterial());
    const godot::Ref<godot::Texture2D> snowCover = createSnowTexture(snow);
    terrain->showSnow(snowCover);
    objects->load(m_scenery, snowCover);
    if (snowCover.is_valid()) {
        auto *skyDepth = get_node<SkyDepth>("SkyDepth");
        if (!skyDepth)
            return "The test scene has no SkyDepth";
        camera->set_cull_mask_value(SkyDepth::SkyLayer, false);
        skyDepth->start(camera);
    }
    m_shownObjects = objects;
    m_sky->setWhiteChristmas(!snow.snow.empty());
    if (!m_sky->showIn(*world, id, m_stars, m_moon))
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

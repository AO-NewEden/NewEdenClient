// SPDX-License-Identifier: GPL-3.0-only
#include "playfield_importer.h"

#include "biome.h"
#include "dds_file.h"
#include "dds_image.h"
#include "fall_water.h"
#include "misplaced.h"
#include "model_changes.h"
#include "original_texture.h"
#include "placed_objects.h"
#include "playfield_scene.h"
#include "playfield_terrain.h"
#include "resource_database.h"
#include "texture_cache.h"
#include "water_nodes.h"

#include <godot_cpp/classes/curve3d.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <span>
#include <unordered_map>
#include <utility>

namespace neweden {

namespace {

const char *const Textures = "res://imported/textures";
const char *const Models = "res://imported/models";
const char *const Grounds = "res://imported/ground";
const char *const Sceneries = "res://imported/playfields"; // see sceneryScene()
const char *const Playfields = "res://playfields";

godot::String text(const std::string &utf8)
{
    return godot::String::utf8(utf8.c_str());
}

std::filesystem::path toPath(const godot::String &path)
{
    return reinterpret_cast<const char8_t *>(path.utf8().get_data());
}

std::string readFile(const std::filesystem::path &path)
{
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

bool writeFile(const std::filesystem::path &path, std::span<const std::byte> contents)
{
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char *>(contents.data()), std::streamsize(contents.size()));
    return bool(file.flush());
}

std::string readResource(const godot::String &path)
{
    return godot::FileAccess::get_file_as_string(path).utf8().get_data();
}

// The game's file that lists the playfield's objects.
godot::String objectsFile(const godot::String &gameFolder, std::uint32_t playfield)
{
    return gameFolder.path_join(godot::vformat("cd_image/data/statels/%d.pf", playfield));
}

// Returns what went wrong, or nothing.
godot::String saveScene(ImportFiles &files, godot::Node *root, const godot::String &path)
{
    godot::Ref<godot::PackedScene> scene;
    scene.instantiate();
    if (scene->pack(root) != godot::OK)
        return godot::vformat("Can't make a scene of %s", root->get_name());
    return files.save(scene, path);
}

// The images as the layers of a texture array in a file. Null if it can't be written or read.
godot::Ref<godot::Texture2DArray> saveTiles(ImportFiles &files,
                                            const std::vector<godot::Ref<godot::Image>> &images,
                                            const godot::String &path)
{
    std::vector<godot::PackedByteArray> contents;
    std::vector<std::span<const std::byte>> layers;
    for (const godot::Ref<godot::Image> &image : images) {
        contents.push_back(image->get_data());
        layers.push_back(std::as_bytes(
                std::span(contents.back().ptr(), std::size_t(contents.back().size()))));
    }
    if (layers.size() == 1) // Godot would open the file as a texture that is no array
        layers.push_back(layers.front());
    const godot::Ref<godot::Image> &first = images.front();
    const auto file = makeDdsArray(std::uint32_t(first->get_width()),
                                   std::uint32_t(first->get_height()),
                                   std::uint32_t(first->get_mipmap_count() + 1), layers,
                                   TextureUse::Color);
    if (file.empty() || !writeFile(files.onDisk(path), file))
        return {};
    return files.load(path);
}

godot::Vector3 toGodot(const std::array<float, 3> &place)
{
    return {place[0], place[1], -place[2]};
}

// To the centimetre: these are numbers that people read.
float tidy(float metres)
{
    return std::round(metres * 100) / 100;
}

// Whether there's a scene that people edit. An exported client can have it in another file, which only
// the loader knows.
bool hasPlayfieldScene(std::uint32_t playfield)
{
    const godot::String path = playfieldScene(playfield);
    return godot::FileAccess::file_exists(path)
            || godot::ResourceLoader::get_singleton()->exists(path);
}

// Adds a node that is saved with the scene.
void add(godot::Node *root, godot::Node *parent, godot::Node *child)
{
    parent->add_child(child);
    child->set_owner(root);
}

} // namespace

godot::String PlayfieldImport::start()
{
    const ResourceDatabase &database = *m_source.database;
    std::string error;
    const auto record = database.read(RecordType::Playfield, m_playfield, error);
    const auto name = record ? readPlayfieldName(*record, error) : std::nullopt;
    const auto groundRecord =
            name ? database.read(RecordType::Ground, m_playfield, error) : std::nullopt;
    auto ground = groundRecord ? readPlayfieldGround(*groundRecord, error) : std::nullopt;
    const auto water = ground ? readPlayfieldWater(*record, error) : std::nullopt;
    if (!water)
        return godot::vformat("Can't read playfield %d: %s", m_playfield, text(error));
    m_name = *name;
    m_ground = std::move(*ground);
    // Of the plain water, the client works out which is the sea. The rest is placed as lakes.
    std::ranges::copy_if(*water, std::back_inserter(m_liquids), [this](const WaterTriangle &one) {
        return (one.type & ~1u) == StillLiquid::Lava
                || (one.type == StillLiquid::Plain && !isInland(m_playfield));
    });
    if (!hasPlayfieldScene(m_playfield)) {
        std::vector<FallOfKind> falls;
        for (WaterFall &fall : FallWater::findFalls(*water, m_ground))
            falls.push_back({fall.still, std::move(fall.guide)});
        m_water = layOutWater(findWaterBodies(markSteepWater(*water), m_ground), falls, m_ground,
                              isInland(m_playfield) ? SeaMap() : findSea(m_ground, *water));
    }

    const godot::String problem = readObjects();
    if (!problem.is_empty())
        return problem;
    // The game's water runs on under the land, much farther than the lakes and rivers that are placed.
    // Trees over it keep the sharp leaves that they have beside water.
    std::vector<PlacedModel> statics;
    for (std::size_t i = 0; i < m_objects.objects.size(); ++i) {
        const PlacedObject &object = m_objects.objects[i];
        statics.push_back({m_isMisplaced[i] ? nullptr : &m_objects.models.at(object.model),
                           placementOf(object)});
    }
    std::vector<PlacedModel> standing = statics;
    std::erase_if(standing, [](const PlacedModel &one) { return !one.model; });
    m_beforeWater = findObjectsAtWater(statics, *water, biomeOf(m_playfield),
                                       isInland(m_playfield) ? SeaMap()
                                                             : findSea(m_ground, *water, standing));

    m_tiles = std::make_unique<GroundTiles>(m_source.database, *m_source.cache,
                                            m_ground.tileTextures);
    std::ranges::copy_if(m_objects.textures, std::back_inserter(m_newTextures),
                         [this](std::uint32_t id) { return !m_source.textures.contains(id); });
    m_problems.resize(m_newTextures.size());
    const std::filesystem::path target = m_source.files.onDisk(Textures);
    m_textures = std::make_unique<BackgroundWork>(
            m_newTextures.size(), [this, target](std::size_t i) {
                const std::uint32_t id = m_newTextures[i];
                std::string &why = m_problems[i];
                const auto file = loadOriginalTexture(*m_source.database, *m_source.cache,
                                                      RecordType::ObjectTexture, id, why);
                if (file.empty())
                    return;
                why.clear(); // if it only can't be kept in the cache, that doesn't matter here
                if (!writeFile(target / (std::to_string(id) + ".dds"), file))
                    why = "its file can't be written";
            });
    return {};
}

godot::String PlayfieldImport::readObjects()
{
    std::string error;
    const std::string file = readFile(toPath(objectsFile(m_source.gameFolder, m_playfield)));
    auto placed = readPlacedObjects(std::as_bytes(std::span(file)), error);
    if (!placed)
        return godot::vformat("Can't read the objects of playfield %d: %s", m_playfield,
                              text(error));
    std::vector<Misplaced> misplaced;
    const godot::String path = godot::vformat("res://changes/%d.txt", m_playfield);
    if (godot::FileAccess::file_exists(path)) { // most playfields have none
        const auto read = readMisplaced(readResource(path), error);
        if (!read)
            return godot::vformat("Can't read %s: %s", path, text(error));
        misplaced = *read;
    }

    m_objects = readObjectModels(*m_source.database, std::move(placed->objects), m_source.changes);
    // The misplaced ones count too, so that taking one more away doesn't give others new names. A
    // model that can't be read is missing with all its objects, which doesn't change any either.
    m_names = placedNames(m_objects.objects, m_source.names);
    for (const PlacedObject &object : m_objects.objects) {
        std::vector<PlacedObject> kept{object};
        removeMisplaced(misplaced, kept);
        m_isMisplaced.push_back(kept.empty());
    }
    return {};
}

godot::String PlayfieldImport::finish()
{
    godot::String error = saveGround();
    if (error.is_empty())
        error = saveScenery();
    if (error.is_empty())
        error = makePlayfield();
    if (error.is_empty())
        error = m_source.files.finishPlayfield(m_playfield);
    m_source.files.release();
    return error;
}

// The ground as the client draws it, in a scene of its own: it's large, and nobody has to look
// through its pieces to find an object.
godot::String PlayfieldImport::saveGround()
{
    std::string error;
    auto textures = m_tiles->textures(error);
    if (!textures)
        return godot::vformat("Can't make the ground: %s", text(error));
    // The tiles go into files of their own. Without a graphics card, as when nothing is shown, Godot
    // couldn't save them with the scene.
    for (std::size_t i = 0; i < textures->arrays.size(); ++i) {
        const godot::String path =
                godot::vformat("%s/%d_tiles%d.dds", Grounds, m_playfield, std::int64_t(i));
        textures->arrays[i] = saveTiles(m_source.files, textures->layers[i], path);
        if (textures->arrays[i].is_null())
            return godot::vformat("Can't write %s", path);
    }
    auto *terrain = memnew(PlayfieldTerrain);
    auto *root = memnew(godot::Node3D);
    root->set_name("Ground");
    describeGround(*root, m_ground, m_liquids);
    godot::String problem;
    if (!terrain->load(std::move(m_ground), *textures, error))
        problem = godot::vformat("Can't make the ground: %s", text(error));
    int number = 0;
    while (terrain->get_child_count() > 0) {
        godot::Node *piece = terrain->get_child(0);
        terrain->remove_child(piece);
        piece->set_name(godot::vformat("Ground %d", ++number));
        add(root, root, piece);
    }
    if (problem.is_empty())
        problem = saveScene(m_source.files, root,
                            godot::vformat("%s/%d.scn", Grounds, m_playfield));
    memdelete(root);
    memdelete(terrain);
    return problem;
}

// The look's meshes in files of their own.
godot::String PlayfieldImport::saveLook(const PlacedObject &object, const ObjectLook &look) const
{
    if (look.mesh.is_null())
        return {};
    const godot::String path = godot::vformat("%s/%s", Models, text(lookName(object)));
    ImportFiles &files = m_source.files;
    godot::String problem;
    for (std::size_t i = 0; i < look.parts.size() && problem.is_empty(); ++i)
        problem = files.save(look.parts[i],
                             godot::vformat("%s_part%d.res", path, std::int64_t(i + 1)));
    if (problem.is_empty() && look.farMesh.is_valid())
        problem = files.save(look.farMesh, path + godot::String("_far.res"));
    describe(look); // once the far mesh has its own file, so that this one only refers to it
    return problem.is_empty() ? files.save(look.mesh, path + godot::String(".res")) : problem;
}

godot::String PlayfieldImport::saveScenery()
{
    ImportFiles &files = m_source.files;
    const auto load = [&files](std::uint32_t id) -> godot::Ref<godot::Texture2D> {
        return files.load(godot::vformat("%s/%d.dds", Textures, id));
    };
    for (std::size_t i = 0; i < m_newTextures.size(); ++i) {
        const std::uint32_t id = m_newTextures[i];
        if (m_problems[i].empty() && load(id).is_null())
            m_problems[i] = "Godot can't read its converted image";
        if (!m_problems[i].empty())
            godot::UtilityFunctions::push_warning(
                    godot::vformat("Object texture %d can't be used: %s", id, text(m_problems[i])));
        m_source.textures[id] = m_problems[i];
    }
    std::unordered_map<std::uint32_t, godot::Ref<godot::Texture2D>> textures;
    godot::Ref<godot::Texture2D> pink;
    for (const std::uint32_t id : m_objects.textures) {
        godot::Ref<godot::Texture2D> texture;
        if (m_source.textures.at(id).empty())
            texture = load(id);
        if (texture.is_null()) {
            if (pink.is_null())
                pink = godot::ImageTexture::create_from_image(createPinkImage({4, 4}));
            texture = pink;
        }
        textures[id] = texture;
    }

    const godot::Ref<godot::PackedScene> ground =
            files.load(godot::vformat("%s/%d.scn", Grounds, m_playfield));
    if (ground.is_null())
        return "Can't open the ground that was just made";
    auto *root = memnew(godot::Node3D);
    root->set_name("Scenery");
    add(root, root, ground->instantiate());
    auto *all = memnew(godot::Node3D);
    all->set_name("Objects");
    add(root, root, all);

    godot::String problem;
    std::map<std::string, ObjectLook> looks;
    std::map<std::string, godot::Node3D *> groups;
    std::int64_t count = 0;
    for (std::size_t i = 0; i < m_objects.objects.size() && problem.is_empty(); ++i) {
        const PlacedObject &object = m_objects.objects[i];
        if (m_isMisplaced[i])
            continue;
        const auto [found, isNew] = looks.try_emplace(lookName(object));
        ObjectLook &look = found->second;
        if (isNew) {
            look = createObjectLook(object, m_objects, textures);
            problem = saveLook(object, look);
        }
        if (look.mesh.is_null())
            continue;
        godot::Node3D *&group = groups[m_names[i].group];
        if (!group) {
            group = memnew(godot::Node3D);
            group->set_name(text(m_names[i].group));
            add(root, all, group);
        }
        auto *node = memnew(godot::MeshInstance3D);
        node->set_name(text(m_names[i].name));
        node->set_mesh(look.mesh);
        node->set_transform(toTransform(placementOf(object)));
        describePlace(*node, m_beforeWater[i]);
        add(root, group, node);
        for (std::size_t p = 0; p < look.parts.size(); ++p) {
            auto *part = memnew(godot::MeshInstance3D);
            part->set_name(godot::vformat("Part %d", std::int64_t(p + 1)));
            part->set_mesh(look.parts[p]);
            add(root, node, part);
        }
        int light = 0;
        for (godot::OmniLight3D *lamp : createLamps(object, m_objects)) {
            lamp->set_name(godot::vformat("Light %d", ++light));
            add(root, node, lamp);
        }
        ++count;
    }
    if (problem.is_empty())
        problem = saveScene(files, root, sceneryScene(m_playfield));
    memdelete(root);
    if (problem.is_empty())
        godot::UtilityFunctions::print(godot::vformat(
                "Imported %d objects of playfield %d; %d more are misplaced or have nothing to draw",
                count, m_playfield, std::int64_t(m_objects.objects.size()) - count));
    return problem;
}

// The scene that people edit, unless there is one.
godot::String PlayfieldImport::makePlayfield() const
{
    const godot::String path = playfieldScene(m_playfield);
    if (hasPlayfieldScene(m_playfield)) {
        if (!m_source.files.makesPackages()) // an exported client's scenes can't be edited anyway
            godot::UtilityFunctions::print(godot::vformat("%s is kept as it is", path));
        return {};
    }
    const godot::Ref<godot::PackedScene> scenery = m_source.files.load(sceneryScene(m_playfield));
    if (scenery.is_null())
        return "Can't open the scenery that was just made";
    auto *root = memnew(godot::Node3D);
    root->set_name(text(m_name).strip_edges().validate_node_name());
    addWater(root); // first, as nobody would find it below thousands of objects
    godot::Node *instance = scenery->instantiate(godot::PackedScene::GEN_EDIT_STATE_INSTANCE);
    add(root, root, instance);
    root->set_editable_instance(instance, true);
    const godot::String problem = saveScene(m_source.files, root, path);
    memdelete(root);
    if (problem.is_empty())
        godot::UtilityFunctions::print(godot::vformat(
                "Made %s, with %d lakes, %d rivers and %d waterfalls", path,
                std::int64_t(m_water.lakes.size()), std::int64_t(m_water.rivers.size()),
                std::int64_t(m_water.falls.size())));
    return problem;
}

void PlayfieldImport::addWater(godot::Node *root) const
{
    auto *all = memnew(godot::Node3D);
    all->set_name("Water");
    add(root, root, all);
    const auto addNamed = [&](godot::Node *node, const char *kind, std::size_t i) {
        node->set_name(godot::vformat("%s %d", kind, std::int64_t(i + 1)));
        add(root, all, node);
    };
    for (std::size_t i = 0; i < m_water.lakes.size(); ++i) {
        const LaidLake &laid = m_water.lakes[i];
        // The node is in the middle, so that it can be found and turned.
        godot::Rect2 box({laid.outline[0][0], -laid.outline[0][1]}, {});
        for (const std::array<float, 2> &corner : laid.outline)
            box = box.expand({corner[0], -corner[1]});
        const godot::Vector3 middle(std::round(box.get_center().x), laid.level,
                                    std::round(box.get_center().y));
        godot::Ref<godot::Curve3D> curve;
        curve.instantiate();
        for (const std::array<float, 2> &corner : laid.outline)
            curve->add_point(toGodot({corner[0], laid.level, corner[1]}) - middle);
        curve->set_closed(true);
        auto *lake = memnew(Lake);
        lake->set_position(middle);
        lake->set_curve(curve);
        lake->setKind(int(laid.kind));
        lake->setStandsStill(laid.standsStill);
        addNamed(lake, "Lake", i);
    }
    for (std::size_t i = 0; i < m_water.rivers.size(); ++i) {
        const LaidRiver &laid = m_water.rivers[i];
        const godot::Vector3 start = toGodot(laid.points.front().place);
        godot::Ref<godot::Curve3D> curve;
        curve.instantiate();
        godot::PackedFloat32Array widths;
        for (const LaidRiver::Point &point : laid.points) {
            curve->add_point(toGodot(point.place) - start, toGodot(point.before),
                             toGodot(point.after));
            widths.push_back(tidy(point.width));
        }
        auto *river = memnew(River);
        river->set_position(start);
        river->set_curve(curve);
        river->setWidths(widths);
        river->setKind(int(laid.kind));
        river->setFlow(tidy(laid.flow));
        river->setRunsOut(laid.runsOut);
        addNamed(river, "River", i);
    }
    for (std::size_t i = 0; i < m_water.falls.size(); ++i) {
        const LaidFall &laid = m_water.falls[i];
        auto *fall = memnew(Waterfall);
        fall->set_position(toGodot(laid.lip));
        fall->set_rotation({0, std::atan2(-laid.way[0], laid.way[1]), 0});
        fall->setWidth(tidy(laid.width));
        fall->setDrop(tidy(laid.drop));
        fall->setReach(tidy(laid.reach));
        fall->setKind(int(laid.kind));
        fall->setFlow(tidy(laid.flow));
        addNamed(fall, "Waterfall", i);
    }
}

void PlayfieldImporter::_bind_methods()
{
}

void PlayfieldImporter::_ready()
{
    const godot::String error = start();
    if (!error.is_empty())
        giveUp(error);
}

void PlayfieldImporter::giveUp(const godot::String &error)
{
    set_process(false);
    godot::UtilityFunctions::push_error(error);
    get_tree()->quit(1);
}

void PlayfieldImporter::_process(double)
{
    if (m_sky) {
        if (!m_sky->isFinished())
            return;
        const godot::String problem = saveSky();
        if (!problem.is_empty()) {
            giveUp(problem);
            return;
        }
        m_sky.reset();
    }
    if (!m_current)
        startNext();
    else if (m_current->isFinished())
        finishCurrent(m_current->finish());
}

godot::String PlayfieldImporter::start()
{
    godot::String folder;
    for (const godot::String &argument : godot::OS::get_singleton()->get_cmdline_user_args()) {
        const godot::String value = argument.get_slice("=", 1);
        if (argument.begins_with("--game="))
            folder = argument.trim_prefix("--game=");
        else if (argument.begins_with("--playfield=") && value.is_valid_int() && value.to_int() > 0
                 && value.to_int() <= UINT32_MAX)
            m_playfields = {std::uint32_t(value.to_int())};
        else if (argument != godot::String(ImportOption)) // that has started this
            return godot::vformat("Unknown option: %s", argument);
    }
    if (folder.is_empty())
        return "Start the importer with: -- --game=<the folder of your Anarchy Online installation> "
               "[--playfield=<the number of one, instead of all>]";

    std::string error;
    m_source.gameFolder = folder;
    m_source.database = ResourceDatabase::open(toPath(folder.path_join("cd_image/data/db")), error);
    if (!m_source.database)
        return godot::vformat("Can't read the game's database: %s", text(error));
    const auto record = m_source.database->read(RecordType::Names, 1, error);
    auto names = record ? readNameTable(*record, error) : std::nullopt;
    if (!names)
        return godot::vformat("Can't read the names of the models: %s", text(error));
    m_source.names = std::move(*names);
    auto changes = readModelChanges(readResource("res://model_changes.txt"), error);
    if (!changes)
        return godot::vformat("Can't read res://model_changes.txt: %s", text(error));
    m_source.changes = std::move(*changes);
    m_source.cache.emplace(toPath(godot::OS::get_singleton()->get_cache_dir().path_join(
            "NewEdenClient/textures")));
    godot::String problem = m_source.files.prepare();
    for (const char *made : {Textures, Models, Grounds, Sceneries, SkyFolder, Playfields}) {
        if (problem.is_empty())
            problem = m_source.files.makeFolder(made);
    }
    if (!problem.is_empty())
        return problem;
    if (m_playfields.empty())
        m_playfields = findPlayfields();
    if (m_playfields.empty())
        return "The game has no outdoor playfield that can be imported";
    m_sky = std::make_unique<SkyPictures>(*m_source.database);
    return {};
}

// The outdoor ones: they have ground in the format that we can read. The others are indoors.
std::vector<std::uint32_t> PlayfieldImporter::findPlayfields() const
{
    std::vector<std::uint32_t> found;
    for (const ResourceDatabase::Entry &entry : m_source.database->entries(RecordType::Ground)) {
        std::string error;
        const auto record = m_source.database->read(entry.type, entry.id, error);
        if (record && !isKnownGroundFormat(*record))
            continue;
        if (godot::FileAccess::file_exists(objectsFile(m_source.gameFolder, entry.id)))
            found.push_back(entry.id); // a damaged one too, so that it's reported
        else
            godot::UtilityFunctions::print(godot::vformat(
                    "Playfield %d is left out, as the game has no objects for it", entry.id));
    }
    return found;
}

void PlayfieldImporter::startNext()
{
    if (m_started == m_playfields.size()) {
        end();
        return;
    }
    const std::uint32_t playfield = m_playfields[m_started++];
    if (m_playfields.size() > 1)
        godot::UtilityFunctions::print(godot::vformat("Playfield %d, %d of %d", playfield,
                                                      std::int64_t(m_started),
                                                      std::int64_t(m_playfields.size())));
    m_current = std::make_unique<PlayfieldImport>(m_source, playfield);
    const godot::String error = m_current->start();
    if (!error.is_empty())
        finishCurrent(error);
}

// One that can't be imported doesn't keep the others from it.
void PlayfieldImporter::finishCurrent(const godot::String &error)
{
    m_current.reset();
    if (error.is_empty())
        return;
    godot::UtilityFunctions::push_error(error);
    m_failed.push_back(m_playfields[m_started - 1]);
}

void PlayfieldImporter::end()
{
    set_process(false);
    if (m_playfields.size() > 1) {
        godot::String failed;
        for (const std::uint32_t playfield : m_failed)
            failed += godot::vformat(" %d", playfield);
        godot::UtilityFunctions::print(
                godot::vformat("Imported %d of %d playfields",
                               std::int64_t(m_playfields.size() - m_failed.size()),
                               std::int64_t(m_playfields.size()))
                + (failed.is_empty() ? godot::String() : ". These failed:" + failed));
    }
    get_tree()->quit(m_failed.empty() ? 0 : 1);
}

// The same for all playfields. One that can't be read is left out; that was warned of already.
godot::String PlayfieldImporter::saveSky()
{
    const godot::Ref<godot::Image> stars = m_sky->stars();
    const godot::Ref<godot::Image> moon = m_sky->moon();
    godot::String problem;
    if (stars.is_valid())
        problem = m_source.files.save(stars, SkyStars);
    if (problem.is_empty() && moon.is_valid())
        problem = m_source.files.save(moon, SkyMoon);
    return problem.is_empty() ? m_source.files.finishSky() : problem;
}

} // namespace neweden

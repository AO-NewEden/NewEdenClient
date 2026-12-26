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
#include "playfield_terrain.h"
#include "resource_database.h"
#include "texture_cache.h"
#include "water_nodes.h"

#include <godot_cpp/classes/curve3d.hpp>
#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/resource_saver.hpp>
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
const char *const Sceneries = "res://imported/playfields";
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

// Under the resource's path, so that what uses it only refers to that. Returns what went wrong, or
// nothing.
godot::String save(const godot::Ref<godot::Resource> &resource, const godot::String &path)
{
    using Saver = godot::ResourceSaver;
    resource->take_over_path(path); // an earlier one may still be loaded
    if (Saver::get_singleton()->save(resource, path, Saver::FLAG_COMPRESS) != godot::OK)
        return godot::vformat("Can't write %s", path);
    return {};
}

godot::String saveScene(godot::Node *root, const godot::String &path)
{
    godot::Ref<godot::PackedScene> scene;
    scene.instantiate();
    if (scene->pack(root) != godot::OK)
        return godot::vformat("Can't make a scene of %s", root->get_name());
    return save(scene, path);
}

// The images as the layers of a texture array in a file. Null if it can't be written or read.
godot::Ref<godot::Texture2DArray> saveTiles(const std::vector<godot::Ref<godot::Image>> &images,
                                            const godot::String &path)
{
    std::vector<godot::PackedByteArray> contents;
    std::vector<std::span<const std::byte>> layers;
    for (const godot::Ref<godot::Image> &image : images) {
        contents.push_back(image->get_data());
        layers.push_back(std::as_bytes(
                std::span(contents.back().ptr(), std::size_t(contents.back().size()))));
    }
    const godot::Ref<godot::Image> &first = images.front();
    const auto file = makeDdsArray(std::uint32_t(first->get_width()),
                                   std::uint32_t(first->get_height()),
                                   std::uint32_t(first->get_mipmap_count() + 1), layers,
                                   TextureUse::Color);
    if (file.empty()
        || !writeFile(toPath(godot::ProjectSettings::get_singleton()->globalize_path(path)), file))
        return {};
    return godot::ResourceLoader::get_singleton()->load(path);
}

godot::String sceneToEdit(std::uint32_t playfield)
{
    return godot::vformat("%s/%d.tscn", Playfields, playfield);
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

// Adds a node that is saved with the scene.
void add(godot::Node *root, godot::Node *parent, godot::Node *child)
{
    parent->add_child(child);
    child->set_owner(root);
}

// The file name for a model with an object's swapped textures.
std::string lookOf(const PlacedObject &object)
{
    std::string name = std::to_string(object.model);
    if (object.textures.empty())
        return name;
    std::uint64_t sum = 14695981039346656037u; // FNV-1a
    for (const PlacedObject::TextureSwap &swap : object.textures) {
        for (const std::uint32_t number : {swap.part, swap.texture}) {
            for (int shift = 0; shift < 32; shift += 8) {
                sum ^= (number >> shift) & 0xff;
                sum *= 1099511628211u;
            }
        }
    }
    return name + "_" + godot::String::num_uint64(sum, 16).utf8().get_data();
}

} // namespace

void PlayfieldImporter::_bind_methods()
{
}

void PlayfieldImporter::_ready()
{
    const godot::String error = start();
    if (!error.is_empty())
        end(error);
}

void PlayfieldImporter::_process(double)
{
    if (!m_tiles || !m_textures || !m_tiles->isFinished() || !m_textures->isFinished())
        return;
    end(finish());
}

void PlayfieldImporter::end(const godot::String &error)
{
    set_process(false);
    if (!error.is_empty())
        godot::UtilityFunctions::push_error(error);
    get_tree()->quit(error.is_empty() ? 0 : 1);
}

// Reads the playfield, and starts converting its textures in the background.
godot::String PlayfieldImporter::start()
{
    godot::String folder;
    for (const godot::String &argument : godot::OS::get_singleton()->get_cmdline_user_args()) {
        const godot::String value = argument.get_slice("=", 1);
        if (argument.begins_with("--game="))
            folder = argument.trim_prefix("--game=");
        else if (argument.begins_with("--playfield=") && value.is_valid_int() && value.to_int() > 0
                 && value.to_int() <= UINT32_MAX)
            m_playfield = std::uint32_t(value.to_int());
        else
            return godot::vformat("Unknown option: %s", argument);
    }
    if (folder.is_empty() || m_playfield == 0)
        return "Start the importer with: -- --game=<the folder of your Anarchy Online installation> "
               "--playfield=<its number>";

    std::string error;
    m_database = ResourceDatabase::open(toPath(folder.path_join("cd_image/data/db")), error);
    if (!m_database)
        return godot::vformat("Can't read the game's database: %s", text(error));
    const auto record = m_database->read(RecordType::Playfield, m_playfield, error);
    const auto name = record ? readPlayfieldName(*record, error) : std::nullopt;
    const auto groundRecord =
            name ? m_database->read(RecordType::Ground, m_playfield, error) : std::nullopt;
    auto ground = groundRecord ? readPlayfieldGround(*groundRecord, error) : std::nullopt;
    const auto water = ground ? readPlayfieldWater(*record, error) : std::nullopt;
    if (!water)
        return godot::vformat("Can't read playfield %d: %s", m_playfield, text(error));
    m_name = *name;
    m_ground = std::move(*ground);
    if (!godot::FileAccess::file_exists(sceneToEdit(m_playfield))) {
        std::vector<FallOfKind> falls;
        for (WaterFall &fall : FallWater::findFalls(*water, m_ground))
            falls.push_back({fall.still, std::move(fall.guide)});
        m_water = layOutWater(findWaterBodies(markSteepWater(*water), m_ground), falls, m_ground,
                              isInland(m_playfield) ? SeaMap() : findSea(m_ground, *water));
    }

    const godot::String problem = readObjects(folder);
    if (!problem.is_empty())
        return problem;

    for (const char *made : {Textures, Models, Grounds, Sceneries, Playfields}) {
        if (godot::DirAccess::make_dir_recursive_absolute(made) != godot::OK)
            return godot::vformat("Can't make the folder %s", made);
    }
    const TextureCache cache(toPath(godot::OS::get_singleton()->get_cache_dir().path_join(
            "NewEdenClient/textures")));
    m_tiles = std::make_unique<GroundTiles>(m_database, cache, m_ground.tileTextures);
    m_problems.resize(m_objects.textures.size());
    const std::filesystem::path target =
            toPath(godot::ProjectSettings::get_singleton()->globalize_path(Textures));
    m_textures = std::make_unique<BackgroundWork>(
            m_objects.textures.size(), [this, cache, target](std::size_t i) {
                const std::uint32_t id = m_objects.textures[i];
                std::string &why = m_problems[i];
                const auto file = loadOriginalTexture(*m_database, cache,
                                                      RecordType::ObjectTexture, id, why);
                if (file.empty())
                    return;
                why.clear(); // if it only can't be kept in the cache, that doesn't matter here
                if (!writeFile(target / (std::to_string(id) + ".dds"), file))
                    why = "its file can't be written";
            });
    return {};
}

godot::String PlayfieldImporter::readObjects(const godot::String &gameFolder)
{
    std::string error;
    const auto nameRecord = m_database->read(RecordType::Names, 1, error);
    const auto names = nameRecord ? readNameTable(*nameRecord, error) : std::nullopt;
    if (!names)
        return godot::vformat("Can't read the names of the models: %s", text(error));

    const std::string file = readFile(toPath(
            gameFolder.path_join(godot::vformat("cd_image/data/statels/%d.pf", m_playfield))));
    auto placed = readPlacedObjects(std::as_bytes(std::span(file)), error);
    if (!placed)
        return godot::vformat("Can't read the objects of playfield %d: %s", m_playfield,
                              text(error));
    const auto changes = readModelChanges(readResource("res://model_changes.txt"), error);
    if (!changes)
        return godot::vformat("Can't read res://model_changes.txt: %s", text(error));
    std::vector<Misplaced> misplaced;
    const godot::String path = godot::vformat("res://changes/%d.txt", m_playfield);
    if (godot::FileAccess::file_exists(path)) { // most playfields have none
        const auto read = readMisplaced(readResource(path), error);
        if (!read)
            return godot::vformat("Can't read %s: %s", path, text(error));
        misplaced = *read;
    }

    m_objects = readObjectModels(*m_database, std::move(placed->objects), *changes);
    // The misplaced ones count too, so that taking one more away doesn't give others new names. A
    // model that can't be read is missing with all its objects, which doesn't change any either.
    m_names = placedNames(m_objects.objects, *names);
    for (const PlacedObject &object : m_objects.objects) {
        std::vector<PlacedObject> kept{object};
        removeMisplaced(misplaced, kept);
        m_isMisplaced.push_back(kept.empty());
    }
    return {};
}

godot::String PlayfieldImporter::finish()
{
    godot::String error = saveGround();
    if (error.is_empty())
        error = saveScenery();
    if (error.is_empty())
        error = makePlayfield();
    return error;
}

// The ground as the client draws it, in a scene of its own: it's large, and nobody has to look
// through its pieces to find an object.
godot::String PlayfieldImporter::saveGround()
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
        textures->arrays[i] = saveTiles(textures->layers[i], path);
        if (textures->arrays[i].is_null())
            return godot::vformat("Can't write %s", path);
    }
    auto *terrain = memnew(PlayfieldTerrain);
    auto *root = memnew(godot::Node3D);
    root->set_name("Ground");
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
        problem = saveScene(root, godot::vformat("%s/%d.scn", Grounds, m_playfield));
    memdelete(root);
    memdelete(terrain);
    return problem;
}

godot::String PlayfieldImporter::saveScenery()
{
    auto *loader = godot::ResourceLoader::get_singleton();
    std::unordered_map<std::uint32_t, godot::Ref<godot::Texture2D>> textures;
    godot::Ref<godot::Texture2D> pink;
    for (std::size_t i = 0; i < m_objects.textures.size(); ++i) {
        const std::uint32_t id = m_objects.textures[i];
        godot::Ref<godot::Texture2D> texture;
        if (m_problems[i].empty()) {
            texture = loader->load(godot::vformat("%s/%d.dds", Textures, id));
            if (texture.is_null())
                m_problems[i] = "Godot can't read its converted image";
        }
        if (texture.is_null()) {
            godot::UtilityFunctions::push_warning(
                    godot::vformat("Object texture %d can't be used: %s", id, text(m_problems[i])));
            if (pink.is_null())
                pink = godot::ImageTexture::create_from_image(createPinkImage({4, 4}));
            texture = pink;
        }
        textures[id] = texture;
    }

    const godot::Ref<godot::PackedScene> ground =
            loader->load(godot::vformat("%s/%d.scn", Grounds, m_playfield));
    if (ground.is_null())
        return "Can't open the ground that was just made";
    auto *root = memnew(godot::Node3D);
    root->set_name("Scenery");
    add(root, root, ground->instantiate());
    auto *all = memnew(godot::Node3D);
    all->set_name("Objects");
    add(root, root, all);

    godot::String problem;
    std::map<std::string, std::vector<godot::Ref<godot::ArrayMesh>>> looks;
    std::map<std::string, godot::Node3D *> groups;
    std::int64_t count = 0;
    for (std::size_t i = 0; i < m_objects.objects.size() && problem.is_empty(); ++i) {
        const PlacedObject &object = m_objects.objects[i];
        if (m_isMisplaced[i])
            continue;
        const std::string look = lookOf(object);
        const auto [found, isNew] = looks.try_emplace(look);
        std::vector<godot::Ref<godot::ArrayMesh>> &meshes = found->second;
        if (isNew) {
            meshes = createObjectMeshes(object, m_objects, textures);
            for (std::size_t m = 0; m < meshes.size() && problem.is_empty(); ++m) {
                const godot::String part =
                        m == 0 ? godot::String() : godot::vformat("_part%d", std::int64_t(m));
                problem = save(meshes[m],
                               godot::vformat("%s/%s%s.res", Models, text(look), part));
            }
        }
        if (meshes.empty())
            continue;
        godot::Node3D *&group = groups[m_names[i].group];
        if (!group) {
            group = memnew(godot::Node3D);
            group->set_name(text(m_names[i].group));
            add(root, all, group);
        }
        auto *node = memnew(godot::MeshInstance3D);
        node->set_name(text(m_names[i].name));
        node->set_mesh(meshes.front());
        node->set_transform(objectPlace(object));
        add(root, group, node);
        for (std::size_t m = 1; m < meshes.size(); ++m) {
            auto *part = memnew(godot::MeshInstance3D);
            part->set_name(godot::vformat("Part %d", std::int64_t(m)));
            part->set_mesh(meshes[m]);
            add(root, node, part);
        }
        ++count;
    }
    if (problem.is_empty())
        problem = saveScene(root, godot::vformat("%s/%d.scn", Sceneries, m_playfield));
    memdelete(root);
    if (problem.is_empty())
        godot::UtilityFunctions::print(godot::vformat(
                "Imported %d objects of playfield %d; %d more are misplaced or have nothing to draw",
                count, m_playfield, std::int64_t(m_objects.objects.size()) - count));
    return problem;
}

// The scene that people edit, unless there is one.
godot::String PlayfieldImporter::makePlayfield() const
{
    const godot::String path = sceneToEdit(m_playfield);
    if (godot::FileAccess::file_exists(path)) {
        godot::UtilityFunctions::print(godot::vformat("%s is kept as it is", path));
        return {};
    }
    const godot::Ref<godot::PackedScene> scenery = godot::ResourceLoader::get_singleton()->load(
            godot::vformat("%s/%d.scn", Sceneries, m_playfield));
    if (scenery.is_null())
        return "Can't open the scenery that was just made";
    auto *root = memnew(godot::Node3D);
    root->set_name(text(m_name).strip_edges().validate_node_name());
    addWater(root); // first, as nobody would find it below thousands of objects
    godot::Node *instance = scenery->instantiate(godot::PackedScene::GEN_EDIT_STATE_INSTANCE);
    add(root, root, instance);
    root->set_editable_instance(instance, true);
    const godot::String problem = saveScene(root, path);
    memdelete(root);
    if (problem.is_empty())
        godot::UtilityFunctions::print(godot::vformat(
                "Made %s, with %d lakes, %d rivers and %d waterfalls", path,
                std::int64_t(m_water.lakes.size()), std::int64_t(m_water.rivers.size()),
                std::int64_t(m_water.falls.size())));
    return problem;
}

void PlayfieldImporter::addWater(godot::Node *root) const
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

} // namespace neweden

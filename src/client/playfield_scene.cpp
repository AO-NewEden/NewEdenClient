// SPDX-License-Identifier: GPL-3.0-only
#include "playfield_scene.h"

#include "imported_data.h"
#include "packed_bytes.h"
#include "water_nodes.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/curve3d.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/omni_light3d.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/skin.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <array>
#include <cmath>
#include <map>
#include <utility>

namespace neweden {

namespace {

// The game's z runs the other way from Godot's.
std::array<float, 3> fromGodot(godot::Vector3 v)
{
    return {float(v.x), float(v.y), float(-v.z)};
}

void addLake(const Lake &lake, const godot::Transform3D &place, WaterLayout &layout)
{
    LaidLake laid;
    laid.kind = std::uint32_t(lake.kind());
    laid.level = float(place.origin.y);
    laid.standsStill = lake.standsStill();
    for (const godot::Vector2 corner : lake.outline()) {
        const std::array<float, 3> at = fromGodot(place.xform(godot::Vector3(corner.x, 0, corner.y)));
        laid.outline.push_back({at[0], at[2]});
    }
    if (laid.outline.size() >= 3)
        layout.lakes.push_back(std::move(laid));
}

void addRiver(const River &river, const godot::Transform3D &place, WaterLayout &layout)
{
    LaidRiver laid;
    laid.kind = std::uint32_t(river.kind());
    laid.flow = river.flow();
    laid.runsOut = river.runsOut();
    const godot::Ref<godot::Curve3D> curve = river.get_curve();
    const godot::PackedFloat32Array widths = river.widths();
    for (int i = 0; curve.is_valid() && i < curve->get_point_count(); ++i) {
        LaidRiver::Point point;
        point.place = fromGodot(place.xform(curve->get_point_position(i)));
        point.before = fromGodot(place.basis.xform(curve->get_point_in(i)));
        point.after = fromGodot(place.basis.xform(curve->get_point_out(i)));
        point.width = i < widths.size() ? widths[i] : River::DefaultWidth;
        laid.points.push_back(point);
    }
    if (laid.points.size() >= 2)
        layout.rivers.push_back(std::move(laid));
}

void addWaterfall(const Waterfall &fall, const godot::Transform3D &place, WaterLayout &layout)
{
    const std::array<float, 3> way = fromGodot(-place.basis.get_column(2));
    const float length = std::hypot(way[0], way[2]);
    if (length <= 0)
        return; // it looks straight up or down
    LaidFall laid;
    laid.kind = std::uint32_t(fall.kind());
    laid.lip = fromGodot(place.origin);
    laid.way = {way[0] / length, way[2] / length};
    laid.width = fall.width();
    laid.drop = fall.drop();
    laid.reach = fall.reach();
    laid.flow = fall.flow();
    layout.falls.push_back(laid);
}

// Returns whether the node is water.
bool addWater(const godot::Node &node, const godot::Transform3D &place, WaterLayout &layout)
{
    if (const auto *lake = godot::Object::cast_to<Lake>(&node))
        addLake(*lake, place, layout);
    else if (const auto *river = godot::Object::cast_to<River>(&node))
        addRiver(*river, place, layout);
    else if (const auto *fall = godot::Object::cast_to<Waterfall>(&node))
        addWaterfall(*fall, place, layout);
    else
        return false;
    return true;
}

// The nodes aren't in the tree, so they don't know their places in the world.
godot::Transform3D placeOf(const godot::Node &node, const godot::Transform3D &parent)
{
    const auto *placed = godot::Object::cast_to<godot::Node3D>(&node);
    if (!placed)
        return parent;
    return placed->is_set_as_top_level() ? placed->get_transform()
                                         : parent * placed->get_transform();
}

void addWaters(const godot::Node &node, const godot::Transform3D &parent, WaterLayout &layout)
{
    const godot::Transform3D place = placeOf(node, parent);
    addWater(node, place, layout);
    for (int i = 0; i < node.get_child_count(); ++i)
        addWaters(*node.get_child(i), place, layout);
}

godot::Ref<godot::PackedScene> emptyScene()
{
    godot::Ref<godot::PackedScene> scene;
    scene.instantiate();
    auto *root = memnew(godot::Node3D);
    root->set_name("Scenery");
    scene->pack(root);
    memdelete(root);
    return scene;
}

// The node as a mesh that can be drawn together with others, or null if it has to be left as it is.
godot::MeshInstance3D *asPlainMesh(godot::Node *node)
{
    auto *mesh = godot::Object::cast_to<godot::MeshInstance3D>(node);
    if (!mesh || mesh->get_class() != godot::String("MeshInstance3D")
        || mesh->get_script().get_type() != godot::Variant::NIL || mesh->get_mesh().is_null()
        || mesh->get_skin().is_valid() || mesh->get_material_overlay().is_valid()
        || mesh->get_cast_shadows_setting() != godot::GeometryInstance3D::SHADOW_CASTING_SETTING_ON
        || mesh->get_layer_mask() != 1 || mesh->get_transparency() != 0
        || mesh->get_visibility_range_begin() != 0 || mesh->get_visibility_range_end() != 0
        || !mesh->get_visibility_parent().is_empty())
        return nullptr;
    for (std::int32_t i = 0; i < mesh->get_mesh()->get_surface_count(); ++i) {
        // Lines and points aren't triangles, which is all that is drawn together.
        const godot::Ref<godot::ArrayMesh> own = mesh->get_mesh();
        if (own.is_valid()
            && own->surface_get_primitive_type(i) != godot::Mesh::PRIMITIVE_TRIANGLES)
            return nullptr;
    }
    return mesh;
}

DressedMesh dressedMesh(const godot::MeshInstance3D &node)
{
    DressedMesh result{node.get_mesh(), {}};
    const std::int32_t surfaces = result.mesh->get_surface_count();
    const godot::Ref<godot::Material> all = node.get_material_override();
    bool isDressed = false;
    for (std::int32_t i = 0; i < surfaces; ++i) {
        const godot::Ref<godot::Material> own =
                all.is_valid() || i >= node.get_surface_override_material_count()
                ? all
                : node.get_surface_override_material(i);
        isDressed = isDressed || own.is_valid();
        result.materials.push_back(own);
    }
    if (!isDressed)
        result.materials.clear();
    return result;
}

// Whether the node shows nothing, now that what was in it is drawn otherwise.
bool isEmpty(const godot::Node &node)
{
    return node.get_child_count() == 0 && node.get_class() == godot::String("Node3D")
            && node.get_script().get_type() == godot::Variant::NIL;
}

class SceneReader
{
public:
    explicit SceneReader(PlayfieldScene &result) : m_result(result) {}

    // Takes what the client draws itself out of the node, and says whether nothing is left of it.
    bool read(godot::Node &node, const godot::Transform3D &parent, bool isShown)
    {
        const godot::Transform3D place = placeOf(node, parent);
        const auto *placed = godot::Object::cast_to<godot::Node3D>(&node);
        isShown = isShown && (!placed || placed->is_visible());
        if (node.has_meta(Ground)) {
            readGround(node);
            return false;
        }
        const bool isWater = addWater(node, place, m_result.water);
        auto *lamp = godot::Object::cast_to<godot::Light3D>(&node);
        if (lamp && isShown && lamp->is_in_group(NightLights) && lamp->get_child_count() == 0) {
            addLamp(*lamp, place);
            return true;
        }
        godot::MeshInstance3D *mesh = isShown && !isWater ? asPlainMesh(&node) : nullptr;
        if (mesh)
            addObject(*mesh, place);
        // From the first to the last, as that is the order in which soft leaves are drawn over each
        // other. They are taken out from the end, which is much faster.
        std::vector<godot::Node *> finished;
        for (int i = 0; i < node.get_child_count(); ++i) {
            godot::Node *child = node.get_child(i);
            if (read(*child, place, isShown))
                finished.push_back(child);
        }
        for (auto child = finished.rbegin(); child != finished.rend(); ++child) {
            node.remove_child(*child);
            memdelete(*child);
        }
        if (mesh && node.get_child_count() > 0)
            mesh->set_mesh({}); // it still says where the others are
        return (mesh || isWater) ? node.get_child_count() == 0 : isEmpty(node);
    }

    static constexpr const char *Ground = "ground"; // metadata, as packGround() makes it
    static constexpr const char *Liquids = "liquids"; // the same, by packWater()
    static constexpr const char *AtWater = "before_water"; // on objects: one of these
    static constexpr const char *OnlyBefore = "only";
    static constexpr const char *AlsoBefore = "also";

private:
    void readGround(const godot::Node &node)
    {
        const godot::PackedByteArray ground = node.get_meta(Ground);
        const godot::PackedByteArray liquids = node.get_meta(Liquids, godot::PackedByteArray());
        auto readableGround = unpackGround(bytesOf(ground));
        auto readableLiquids = unpackWater(bytesOf(liquids));
        if (!readableGround || !readableLiquids)
            return;
        m_result.ground = std::move(*readableGround);
        m_result.liquids = std::move(*readableLiquids);
        for (int i = 0; i < node.get_child_count() && m_result.groundMaterial.is_null(); ++i) {
            const auto *piece = godot::Object::cast_to<godot::MeshInstance3D>(node.get_child(i));
            if (piece)
                m_result.groundMaterial = piece->get_material_override();
        }
    }

    // It's copied, as it's still in the scene's tree.
    void addLamp(const godot::Light3D &node, godot::Transform3D place)
    {
        auto *lamp = godot::Object::cast_to<godot::Light3D>(node.duplicate());
        if (!lamp)
            return;
        // An object's size doesn't change its lamps' light.
        place.basis = godot::Object::cast_to<godot::OmniLight3D>(lamp)
                ? godot::Basis()
                : place.basis.orthonormalized();
        lamp->set_transform(place);
        m_result.scenery.lamps.push_back(lamp);
    }

    // With the parts that lie in it, which it takes away.
    void addObject(godot::MeshInstance3D &node, const godot::Transform3D &place)
    {
        std::vector<DressedMesh> meshes{dressedMesh(node)};
        for (int i = 0; i < node.get_child_count();) {
            godot::Node *child = node.get_child(i);
            const godot::MeshInstance3D *part = asPlainMesh(child);
            if (!part || !part->is_visible() || part->get_child_count() > 0
                || part->get_transform() != godot::Transform3D()) {
                ++i;
                continue;
            }
            meshes.push_back(dressedMesh(*part));
            node.remove_child(child);
            memdelete(child);
        }
        std::vector<std::uint64_t> key;
        for (const DressedMesh &mesh : meshes) {
            key.push_back(mesh.mesh->get_instance_id());
            key.push_back(mesh.materials.size());
            for (const godot::Ref<godot::Material> &material : mesh.materials)
                key.push_back(material.is_valid() ? material->get_instance_id() : 0);
        }
        Scenery &scenery = m_result.scenery;
        const auto [look, isNew] = m_looks.try_emplace(std::move(key), scenery.looks.size());
        if (isNew)
            scenery.looks.push_back(readLook(meshes));
        const godot::String beforeWater = node.get_meta(AtWater, "");
        scenery.objects.push_back({look->second, toPlacement(place), BeforeWater::No});
        if (beforeWater == godot::String(OnlyBefore))
            scenery.objects.back().beforeWater = BeforeWater::Only;
        else if (beforeWater == godot::String(AlsoBefore))
            scenery.objects.back().beforeWater = BeforeWater::Also;
    }

    PlayfieldScene &m_result;
    // By the meshes and materials that they are made of. The looks keep all of these alive, so no
    // other gets the same number.
    std::map<std::vector<std::uint64_t>, std::size_t> m_looks;
};

} // namespace

godot::String playfieldScene(std::uint32_t playfield)
{
    return godot::vformat("res://playfields/%d.tscn", playfield);
}

godot::String sceneryScene(std::uint32_t playfield)
{
    return godot::vformat("res://imported/playfields/%d.scn", playfield);
}

bool isImported(std::uint32_t playfield)
{
    auto *loader = godot::ResourceLoader::get_singleton();
    return loader->exists(playfieldScene(playfield)) && loader->exists(sceneryScene(playfield));
}

void describeGround(godot::Node &node, const PlayfieldGround &ground,
                    std::span<const WaterTriangle> liquids)
{
    node.set_meta(SceneReader::Ground, toPacked(packGround(ground)));
    node.set_meta(SceneReader::Liquids, toPacked(packWater(liquids)));
}

void describePlace(godot::Node &node, BeforeWater beforeWater)
{
    if (beforeWater != BeforeWater::No)
        node.set_meta(SceneReader::AtWater, beforeWater == BeforeWater::Only
                                                    ? SceneReader::OnlyBefore
                                                    : SceneReader::AlsoBefore);
}

std::optional<PlayfieldScene> openPlayfield(const godot::Ref<godot::PackedScene> &scene,
                                            godot::String &error)
{
    godot::Node *root = scene.is_valid() ? scene->instantiate() : nullptr;
    if (!root) {
        error = "its scene can't be opened";
        return std::nullopt;
    }
    PlayfieldScene result;
    SceneReader(result).read(*root, godot::Transform3D(), true);
    result.rest = root;
    // Things that Godot can't sort by distance are drawn in the order of their looks. That is the
    // order of the models' numbers, wherever they are in the scene.
    orderLooks(result.scenery, [&looks = result.scenery.looks](std::size_t a, std::size_t b) {
        const godot::String first = looks[a].mesh->get_path();
        const godot::String second = looks[b].mesh->get_path();
        return first.length() != second.length() ? first.length() < second.length()
                                                 : first < second;
    });
    if (result.ground.heights.empty()) {
        error = "its scene has no ground that this client can read; import it again";
        for (godot::Light3D *lamp : result.scenery.lamps)
            memdelete(lamp);
        memdelete(root);
        return std::nullopt;
    }
    return result;
}

std::optional<WaterLayout> readPlacedWater(std::uint32_t playfield)
{
    auto *loader = godot::ResourceLoader::get_singleton();
    const godot::String path = playfieldScene(playfield);
    if (!loader->exists(path))
        return std::nullopt;
    godot::Ref<godot::PackedScene> standIn; // Godot finds it at its path until the end of this
    if (!loader->exists(sceneryScene(playfield))) {
        godot::UtilityFunctions::print(godot::vformat(
                "Playfield %d isn't imported, so it's drawn from the game's files.", playfield));
        standIn = emptyScene();
        standIn->take_over_path(sceneryScene(playfield));
    }
    const godot::Ref<godot::PackedScene> scene = loader->load(path);
    godot::Node *root = scene.is_valid() ? scene->instantiate() : nullptr;
    if (!root) {
        godot::UtilityFunctions::push_warning(godot::vformat(
                "%s can't be opened, so its water isn't used", path));
        return std::nullopt;
    }
    WaterLayout layout;
    addWaters(*root, godot::Transform3D(), layout);
    memdelete(root);
    return layout;
}

} // namespace neweden

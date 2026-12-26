// SPDX-License-Identifier: GPL-3.0-only
#include "playfield_objects.h"

#include "sky_depth.h"
#include "snow_cover.h"
#include "snow_free.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader_material.hpp>

#include <algorithm>
#include <cmath>
#include <future>
#include <map>
#include <tuple>
#include <utility>

namespace neweden {

namespace {

constexpr float Square = 128; // metres; objects in one are drawn together
constexpr std::int32_t FarSquares = 4; // how many of these a square far away is wide
constexpr float HalfDiagonal = 0.71f; // of a square's side: the farthest from its middle
constexpr float FarLevel = 300; // metres; nothing nearer than this is drawn in the simpler way
constexpr float Margin = 10; // metres, so that nothing flickers at the limit

using Material = godot::BaseMaterial3D;

// How far away a model of this size still shows, in metres.
float visibleUpTo(float radius)
{
    return std::min(450 + 180 * radius, 6000.0f);
}

// The game's y is up and its z points north; Godot's z points south.
godot::Vector3 toGodot(const std::array<float, 3> &v)
{
    return {v[0], v[1], -v[2]};
}

// While snow lies, the passes that lay it on leaves (leaf_snow.gdshader), set up but for the
// picture.
struct LeafSnow
{
    godot::Ref<godot::ShaderMaterial> bothSides;
    godot::Ref<godot::ShaderMaterial> oneSided;
};

// Adds the snow pass after the material's last one.
void addLeafSnow(Material &material, const LeafSnow &snow)
{
    const bool bothSides = material.get_cull_mode() == Material::CULL_DISABLED;
    const godot::Ref<godot::ShaderMaterial> pass =
            (bothSides ? snow.bothSides : snow.oneSided)->duplicate();
    pass->set_shader_parameter("albedo_texture", material.get_texture(Material::TEXTURE_ALBEDO));
    if (material.get_transparency() == Material::TRANSPARENCY_ALPHA_SCISSOR)
        pass->set_shader_parameter("alpha_cut", material.get_alpha_scissor_threshold());
    // Blended leaves are sorted with it by distance, which is the same: it must come after them.
    pass->set_render_priority(1);
    godot::Ref<godot::Material> last = &material;
    while (last->get_next_pass().is_valid())
        last = last->get_next_pass();
    last->set_next_pass(pass);
}

// The mesh as it's drawn there: with its leaves cut out if that is before the water, and with snow on
// them while it lies (leafSnow, or null).
godot::Ref<godot::Mesh> prepared(const godot::Ref<godot::Mesh> &mesh, BeforeWater beforeWater,
                                 const LeafSnow *leafSnow)
{
    return withMaterials(mesh, [&](std::int32_t, const godot::Ref<godot::Material> &material) {
        const godot::Ref<Material> own = material;
        if (own.is_null())
            return godot::Ref<godot::Material>();
        // Godot draws blended things over the water in front of them, and water can't mirror them.
        // Leaves can be cut out instead. They have two sides; glass mostly has one.
        const bool isCut = beforeWater != BeforeWater::No && canBeCutOut(**own);
        const bool getsSnow = leafSnow && !own->has_meta(NightGlow) && catchesSnow(**own)
                && own->get_texture(Material::TEXTURE_ALBEDO).is_valid();
        if (!isCut && !getsSnow)
            return godot::Ref<godot::Material>();
        const godot::Ref<Material> changed = own->duplicate();
        if (isCut) {
            changed->set_transparency(Material::TRANSPARENCY_ALPHA_SCISSOR);
            changed->set_alpha_scissor_threshold(0.5f);
            if (beforeWater == BeforeWater::Also) {
                // Only the most solid parts, with the soft leaves over them.
                changed->set_alpha_scissor_threshold(0.8f);
                const godot::Ref<Material> soft = own->duplicate();
                if (soft->has_meta(NightGlow)) {
                    soft->set_feature(Material::FEATURE_EMISSION, false);
                    soft->remove_meta(NightGlow);
                }
                changed->set_next_pass(soft);
            }
        }
        if (getsSnow)
            addLeafSnow(**changed, *leafSnow);
        return godot::Ref<godot::Material>(changed);
    });
}

// The snow over a model where it stands (see makeSnowCover()), drawn with material; null if none
// lies on it.
godot::Ref<godot::Mesh> createSnowMesh(const SnowCoverMesh &cover,
                                       const godot::Ref<godot::Material> &material)
{
    if (cover.corners.empty())
        return {};
    godot::PackedVector3Array positions;
    godot::PackedVector3Array normals;
    godot::PackedVector2Array heights;
    for (std::size_t i = 0; i < cover.positions.size(); ++i) {
        positions.push_back(toGodot(cover.positions[i]));
        normals.push_back(toGodot(cover.normals[i]));
        heights.push_back({cover.heights[i], 0});
    }
    godot::PackedInt32Array corners;
    for (const std::uint32_t corner : cover.corners)
        corners.push_back(std::int32_t(corner));
    godot::Array arrays;
    arrays.resize(godot::Mesh::ARRAY_MAX);
    arrays[godot::Mesh::ARRAY_VERTEX] = positions;
    arrays[godot::Mesh::ARRAY_NORMAL] = normals;
    arrays[godot::Mesh::ARRAY_TEX_UV2] = heights;
    arrays[godot::Mesh::ARRAY_INDEX] = corners;
    godot::Ref<godot::ArrayMesh> mesh;
    mesh.instantiate();
    mesh->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays);
    mesh->surface_set_material(0, material);
    return mesh;
}

// What decides an object's snow cover.
struct SnowPlace
{
    std::array<float, 3> up{}; // the world's up in the model's coordinates
    float metres = 1; // how many a unit of the model is
};

SnowPlace snowPlaceOf(const LaidObject &object)
{
    const auto &axes = object.placement.axes;
    return {{axes[0][1], axes[1][1], axes[2][1]}, std::hypot(axes[1][0], axes[1][1], axes[1][2])};
}

// Which snow cover an object gets: the same for the same look, standing the same way up at the same
// size.
using SnowKey = std::tuple<std::size_t, std::int32_t, std::int32_t, std::int32_t, std::int32_t>;

SnowKey snowKeyOf(const LaidObject &object)
{
    const auto [up, metres] = snowPlaceOf(object);
    const float size = std::hypot(up[0], up[1], up[2]);
    const auto height = std::int32_t(std::lround(metres * 20));
    if (size <= 0)
        return {object.look, 0, 1000, 0, height};
    return {object.look, std::int32_t(std::lround(up[0] / size * 50)),
            std::int32_t(std::lround(up[1] / size * 50)),
            std::int32_t(std::lround(up[2] / size * 50)), height};
}

struct HeightSurface
{
    godot::PackedVector3Array positions;
    godot::PackedVector2Array texturePlaces;
    godot::PackedInt32Array corners;
};

void append(HeightSurface &surface, const Model::Part &part)
{
    const auto first = std::int32_t(surface.positions.size());
    for (const Model::Vertex &vertex : part.vertices) {
        surface.positions.push_back(toGodot(vertex.position));
        surface.texturePlaces.push_back({vertex.texturePlace[0], vertex.texturePlace[1]});
    }
    for (const std::uint16_t corner : part.corners)
        surface.corners.push_back(first + corner);
}

// The look's solid parts as one surface, and its leaves as one for each picture, cut out by it,
// drawn into the sky-depth map with sky_height.gdshader: snow lies on the top of a tree, not on the
// leaves under it. Null if it has none of either.
godot::Ref<godot::Mesh> createHeightMesh(const ObjectLook &look,
                                         const godot::Ref<godot::ShaderMaterial> &material)
{
    const Model &model = *look.shape;
    // The leaves by their picture; 0 for the solid parts.
    std::map<std::uint32_t, HeightSurface> surfaces;
    for (const Model::Part &part : model.parts) {
        if (part.material >= model.materials.size())
            continue;
        const Model::Material &own = model.materials[part.material];
        if (own.blend == Model::Blend::None && own.cutoff == 0 && own.opacity >= 1) {
            append(surfaces[0], part);
        } else if (isLeafy(own) && !own.textures.empty()
                   && look.textures.contains(own.textures.front())) {
            append(surfaces[own.textures.front()], part);
        }
    }
    godot::Ref<godot::ArrayMesh> mesh;
    for (const auto &[texture, surface] : surfaces) {
        if (surface.corners.is_empty())
            continue;
        godot::Array arrays;
        arrays.resize(godot::Mesh::ARRAY_MAX);
        arrays[godot::Mesh::ARRAY_VERTEX] = surface.positions;
        arrays[godot::Mesh::ARRAY_TEX_UV] = surface.texturePlaces;
        arrays[godot::Mesh::ARRAY_INDEX] = surface.corners;
        if (mesh.is_null())
            mesh.instantiate();
        mesh->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays);
        godot::Ref<godot::ShaderMaterial> drawnWith = material;
        if (texture != 0) {
            drawnWith = material->duplicate();
            drawnWith->set_shader_parameter("picture", look.textures.at(texture));
            drawnWith->set_shader_parameter("alpha_cut", 0.5f);
        }
        mesh->surface_set_material(mesh->get_surface_count() - 1, drawnWith);
    }
    return mesh;
}

} // namespace

void PlayfieldObjects::_bind_methods()
{
}

void PlayfieldObjects::addLamps(const std::vector<godot::Light3D *> &lamps)
{
    for (godot::Light3D *light : lamps) {
        m_lamps.push_back({light, float(light->get_param(godot::Light3D::PARAM_ENERGY))});
        light->set_param(godot::Light3D::PARAM_ENERGY, m_lamps.back().energy * m_lampLight);
        light->set_visible(m_lampLight > 0);
        add_child(light);
    }
}

void PlayfieldObjects::addGlows(const godot::Mesh &mesh)
{
    for (std::int32_t i = 0; i < mesh.get_surface_count(); ++i) {
        const godot::Ref<Material> material = mesh.surface_get_material(i);
        if (material.is_null() || !material->has_meta(NightGlow)
            || std::ranges::any_of(m_glows, [&](const Glow &glow) {
                   return glow.material == material;
               }))
            continue;
        m_glows.push_back({material, float(material->get_meta(NightGlow))});
        material->set_emission_energy_multiplier(m_glows.back().strength * m_lampLight);
    }
}

void PlayfieldObjects::setLamps(float light)
{
    if (light == m_lampLight)
        return;
    m_lampLight = light;
    for (const Lamp &lamp : m_lamps) {
        lamp.light->set_param(godot::Light3D::PARAM_ENERGY, lamp.energy * light);
        lamp.light->set_visible(light > 0);
    }
    for (const Glow &glow : m_glows)
        glow.material->set_emission_energy_multiplier(glow.strength * light);
}

void PlayfieldObjects::load(const Scenery &scenery, const godot::Ref<godot::Texture2D> &snowFree)
{
    // While snow lies: a snow cover over each object, snow on leaves, and the height pass for the
    // sky-depth map.
    auto *loader = godot::ResourceLoader::get_singleton();
    godot::Ref<godot::ShaderMaterial> heightMaterial;
    std::map<SnowKey, godot::Ref<godot::Mesh>> snowMeshes; // null where none lies
    LeafSnow leaves;
    if (snowFree.is_valid()) {
        for (const auto &[pass, shader] :
             {std::pair{&leaves.bothSides, "res://leaf_snow.gdshader"},
              std::pair{&leaves.oneSided, "res://leaf_snow_one_sided.gdshader"}}) {
            pass->instantiate();
            (*pass)->set_shader(loader->load(shader));
            (*pass)->set_shader_parameter("snow_cover", snowFree);
            (*pass)->set_shader_parameter("snow_cell", SnowFreeMap::CellSize);
            (*pass)->set_shader_parameter("snow_noise", loader->load("res://wave_noise.tres"));
        }

        godot::Ref<godot::ShaderMaterial> height;
        height.instantiate();
        height->set_shader(loader->load("res://sky_height.gdshader"));
        heightMaterial = height;

        godot::Ref<godot::ShaderMaterial> snow;
        snow.instantiate();
        snow->set_shader(loader->load("res://object_snow.gdshader"));
        snow->set_shader_parameter("snow_cover", snowFree);
        snow->set_shader_parameter("snow_cell", SnowFreeMap::CellSize);
        snow->set_shader_parameter("snow_noise", loader->load("res://wave_noise.tres"));
        // The covers take a while to make, so they are made side by side.
        std::map<SnowKey, std::future<SnowCoverMesh>> making;
        for (const LaidObject &object : scenery.objects) {
            const SnowKey key = snowKeyOf(object);
            const ObjectLook &look = scenery.looks[object.look];
            if (making.contains(key) || look.mesh.is_null())
                continue;
            const auto [up, metres] = snowPlaceOf(object);
            making.emplace(key, std::async(std::launch::async, makeSnowCover,
                                           std::cref(*look.shape), up, metres));
        }
        for (auto &[key, cover] : making)
            snowMeshes.emplace(key, createSnowMesh(cover.get(), snow));
    }
    const auto transformOf = [&](std::size_t i, const godot::Vector3 &squareOrigin) {
        godot::Transform3D place = toTransform(scenery.objects[i].placement);
        place.origin -= squareOrigin;
        return place;
    };
    // The snow covers of the group's objects, inside the object's node, as addSeparate() puts the
    // separate parts.
    const LeafSnow *leafSnow = snowFree.is_valid() ? &leaves : nullptr;
    const auto addSnow = [&](godot::MultiMeshInstance3D *instance, const ObjectGroup &group,
                             float square) {
        if (snowMeshes.empty())
            return;
        const godot::Vector3 origin((float(group.column) + 0.5f) * square, 0,
                                    -(float(group.row) + 0.5f) * square);
        std::map<SnowKey, std::vector<std::size_t>> byCover;
        for (const std::size_t i : group.objects) {
            const SnowKey key = snowKeyOf(scenery.objects[i]);
            const auto found = snowMeshes.find(key);
            if (found != snowMeshes.end() && found->second.is_valid())
                byCover[key].push_back(i);
        }
        const godot::NodePath parent = instance->get_visibility_parent();
        for (const auto &[key, members] : byCover) {
            godot::Ref<godot::MultiMesh> copies;
            copies.instantiate();
            copies->set_transform_format(godot::MultiMesh::TRANSFORM_3D);
            copies->set_mesh(snowMeshes.at(key));
            copies->set_instance_count(std::int32_t(members.size()));
            for (std::size_t m = 0; m < members.size(); ++m)
                copies->set_instance_transform(std::int32_t(m), transformOf(members[m], origin));
            auto *snow = memnew(godot::MultiMeshInstance3D);
            snow->set_multimesh(copies);
            snow->set_visibility_range_begin(instance->get_visibility_range_begin());
            snow->set_visibility_range_begin_margin(instance->get_visibility_range_begin_margin());
            snow->set_visibility_range_end(instance->get_visibility_range_end());
            snow->set_visibility_range_end_margin(instance->get_visibility_range_end_margin());
            instance->add_child(snow);
            if (!parent.is_empty())
                snow->set_visibility_parent(
                        snow->get_path_to(instance->get_node<godot::Node>(parent)));
        }
    };

    using Key = std::pair<std::size_t, BeforeWater>; // of a look
    struct Shape
    {
        godot::Ref<godot::Mesh> mesh; // null if there is nothing to draw
        godot::Ref<godot::Mesh> farMesh; // the same one if there is no simpler one
        std::vector<godot::Ref<godot::Mesh>> separateMeshes; // one for each separate part
        std::vector<godot::Ref<godot::Mesh>> farSeparateMeshes; // none with a simpler model
        godot::Ref<godot::Mesh> heightMesh; // for the sky-depth map, while snow lies
        float radius = 0;
    };
    std::map<Key, Shape> shapes;
    const auto shapeOf = [&](const Key &key) -> const Shape & {
        const auto [found, added] = shapes.try_emplace(key);
        Shape &shape = found->second;
        const ObjectLook &look = scenery.looks[key.first];
        if (!added || look.mesh.is_null())
            return shape;
        const auto prepare = [&](const godot::Ref<godot::Mesh> &mesh) {
            const godot::Ref<godot::Mesh> result = prepared(mesh, key.second, leafSnow);
            addGlows(**result);
            return result;
        };
        shape.mesh = prepare(look.mesh);
        shape.farMesh = shape.mesh;
        if (heightMaterial.is_valid())
            shape.heightMesh = createHeightMesh(look, heightMaterial);
        for (const godot::Ref<godot::Mesh> &part : look.parts)
            shape.separateMeshes.push_back(prepare(part));
        shape.radius = float(shape.mesh->get_aabb().get_size().length()) / 2;
        if (look.farMesh.is_valid())
            shape.farMesh = prepare(look.farMesh);
        else
            shape.farSeparateMeshes = shape.separateMeshes;
        return shape;
    };
    const auto largestIn = [&scenery](const ObjectGroup &group) {
        float largest = 0;
        for (const std::size_t i : group.objects)
            largest = std::max(largest, largestScale(scenery.objects[i].placement));
        return largest;
    };
    const auto addCopies = [&](const ObjectGroup &group, const godot::Ref<godot::Mesh> &mesh,
                               float square) {
        const godot::Vector3 origin((float(group.column) + 0.5f) * square, 0,
                                    -(float(group.row) + 0.5f) * square);
        godot::Ref<godot::MultiMesh> copies;
        copies.instantiate();
        copies->set_transform_format(godot::MultiMesh::TRANSFORM_3D);
        copies->set_mesh(mesh);
        copies->set_instance_count(std::int32_t(group.objects.size()));
        for (std::size_t i = 0; i < group.objects.size(); ++i)
            copies->set_instance_transform(std::int32_t(i), transformOf(group.objects[i], origin));
        auto *instance = memnew(godot::MultiMeshInstance3D);
        instance->set_multimesh(copies);
        instance->set_position(origin);
        add_child(instance);
        return instance;
    };
    // The separate parts' meshes, inside the object's node, at the same places. Call it once the
    // node knows when it shows: visibility ranges aren't passed on to children.
    const auto addSeparate = [](godot::MultiMeshInstance3D *instance,
                                const std::vector<godot::Ref<godot::Mesh>> &meshes) {
        const godot::NodePath parent = instance->get_visibility_parent();
        for (const godot::Ref<godot::Mesh> &mesh : meshes) {
            const godot::Ref<godot::MultiMesh> copies = instance->get_multimesh()->duplicate();
            copies->set_mesh(mesh);
            auto *separate = memnew(godot::MultiMeshInstance3D);
            separate->set_multimesh(copies);
            separate->set_visibility_range_begin(instance->get_visibility_range_begin());
            separate->set_visibility_range_begin_margin(
                    instance->get_visibility_range_begin_margin());
            separate->set_visibility_range_end(instance->get_visibility_range_end());
            separate->set_visibility_range_end_margin(instance->get_visibility_range_end_margin());
            instance->add_child(separate);
            if (!parent.is_empty())
                separate->set_visibility_parent(
                        separate->get_path_to(instance->get_node<godot::Node>(parent)));
        }
    };

    // Limits are measured from about the middle of a square, so half its diagonal more.
    constexpr float FarSquare = Square * float(FarSquares);
    constexpr float FarBegin = FarLevel + FarSquare * HalfDiagonal;
    std::map<std::tuple<Key, std::int32_t, std::int32_t>, godot::MultiMeshInstance3D *> farAway;
    for (const ObjectGroup &group : groupObjects(scenery.objects, FarSquare)) {
        const Key key(group.look, group.beforeWater);
        const Shape &shape = shapeOf(key);
        const float range = visibleUpTo(shape.radius * largestIn(group));
        if (shape.mesh.is_null() || range <= FarBegin)
            continue; // it disappears before the far level begins
        auto *instance = addCopies(group, shape.farMesh, FarSquare);
        instance->set_visibility_range_begin(FarBegin);
        instance->set_visibility_range_begin_margin(Margin);
        instance->set_visibility_range_end(range + FarSquare * HalfDiagonal);
        instance->set_visibility_range_end_margin(Margin);
        addSeparate(instance, shape.farSeparateMeshes);
        addSnow(instance, group, FarSquare);
        farAway[{key, group.column, group.row}] = instance;
    }

    for (const ObjectGroup &group : groupObjects(scenery.objects, Square)) {
        const Key key(group.look, group.beforeWater);
        const Shape &shape = shapeOf(key);
        if (shape.mesh.is_null())
            continue;
        auto *instance = addCopies(group, shape.mesh, Square);
        if (shape.heightMesh.is_valid()) {
            // Only the sky-depth camera sees it, and from wherever it is.
            const godot::Ref<godot::MultiMesh> copies = instance->get_multimesh()->duplicate();
            copies->set_mesh(shape.heightMesh);
            auto *height = memnew(godot::MultiMeshInstance3D);
            height->set_multimesh(copies);
            height->set_layer_mask(1u << (SkyDepth::SkyLayer - 1));
            height->set_cast_shadows_setting(godot::GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
            instance->add_child(height);
        }
        const auto around = farAway.find({key, largeSquare(group.column, FarSquares),
                                          largeSquare(group.row, FarSquares)});
        if (around != farAway.end()) {
            // Godot shows it exactly while the far one is too near to show.
            instance->set_visibility_parent(instance->get_path_to(around->second));
            addSeparate(instance, shape.separateMeshes);
            addSnow(instance, group, Square);
            continue;
        }
        const float range = visibleUpTo(shape.radius * largestIn(group));
        instance->set_visibility_range_end(range + Square * HalfDiagonal);
        instance->set_visibility_range_end_margin(Margin);
        addSeparate(instance, shape.separateMeshes);
        addSnow(instance, group, Square);
    }
}

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#include "playfield_objects.h"

#include "godot_colour.h"
#include "lamp.h"
#include "object_layout.h"
#include "original_texture.h"
#include "pipe.h"
#include "playfield_ground.h"
#include "resource_database.h"
#include "sky_depth.h"
#include "snow_cover.h"
#include "snow_free.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/omni_light3d.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>
#include <future>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <utility>

namespace neweden {

namespace {

constexpr float Square = 128; // metres; objects in one are drawn together
constexpr std::int32_t FarSquares = 4; // how many of these a square far away is wide
constexpr float HalfDiagonal = 0.71f; // of a square's side: the farthest from its middle
constexpr float FarLevel = 300; // metres; nothing nearer than this is drawn in the simpler way
// Radius in metres. The simpler models of larger things, such as rocks and buildings, look different
// enough to notice when they change.
constexpr float LargestSimple = 15;
constexpr float Margin = 10; // metres, so that nothing flickers at the limit
constexpr std::int64_t MostSurfaces = 256; // in one Godot mesh

// Lamps at night. A cover's light grows with its side: the root of its area.
constexpr float CoverGlow = 2.5f; // times its picture
constexpr float TextureGlow = 1.25f; // times its picture, for glowing textures: half (Joe)
constexpr float LampEnergy = 7; // for each metre of the side
constexpr float LeastLampRange = 16; // metres
constexpr float LampRange = 8; // metres more for each metre of the side
constexpr float LampLimit = 250; // metres; farther lamps only show their covers
constexpr float LampShadowLimit = 80; // metres

// How far away a model of this size still shows, in metres.
float visibleUpTo(float radius)
{
    return std::min(450 + 180 * radius, 6000.0f);
}

using TextureMap = std::unordered_map<std::uint32_t, godot::Ref<godot::Texture2D>>;

// The game's y is up and its z points north; Godot's z points south.
godot::Vector3 toGodot(const std::array<float, 3> &v)
{
    return {v[0], v[1], -v[2]};
}

godot::Color color(const std::array<float, 3> &rgb, float alpha = 1)
{
    return {rgb[0], rgb[1], rgb[2], alpha};
}

godot::Ref<godot::StandardMaterial3D> createMaterial(const Model::Material &original,
                                                     const godot::Ref<godot::Texture2D> &texture,
                                                     PlacedObject::BeforeWater beforeWater,
                                                     bool isCover)
{
    using BeforeWater = PlacedObject::BeforeWater;
    using Material = godot::BaseMaterial3D;
    godot::Ref<godot::StandardMaterial3D> material;
    material.instantiate();
    material->set_albedo(workingColour(color(original.diffuse, original.opacity)));
    material->set_roughness(0.85f);
    if (texture.is_valid()) {
        material->set_texture(Material::TEXTURE_ALBEDO, texture);
        material->set_texture_filter(Material::TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC);
    }
    // Other emissive colours aren't drawn, as in MAO: whole lamp posts carry a full white one,
    // though only their covers should look lit.
    if (isCover && texture.is_valid()) { // setLamps() lights it
        material->set_feature(Material::FEATURE_EMISSION, true);
        material->set_emission(workingColour(color(original.emissive)));
        material->set_emission_operator(Material::EMISSION_OP_MULTIPLY);
        material->set_texture(Material::TEXTURE_EMISSION, texture);
        material->set_emission_energy_multiplier(0);
    }

    // When the alpha says where it glows, it isn't about what's solid. Its glow isn't drawn yet.
    const bool usesAlpha = !original.alphaIsLight;
    switch (original.blend) {
    case Model::Blend::Add:
        material->set_transparency(Material::TRANSPARENCY_ALPHA);
        material->set_blend_mode(Material::BLEND_MODE_ADD);
        material->set_shading_mode(Material::SHADING_MODE_UNSHADED);
        break;
    case Model::Blend::Alpha:
        // Godot draws blended things over the water in front of them, and water can't mirror them.
        // Leaves can be cut out instead. They have two sides; glass mostly has one.
        if (beforeWater != BeforeWater::No && original.twoSided && original.opacity >= 1) {
            material->set_transparency(Material::TRANSPARENCY_ALPHA_SCISSOR);
            material->set_alpha_scissor_threshold(0.5f);
            if (beforeWater == BeforeWater::Also) {
                // Only the most solid parts, with the soft leaves over them.
                material->set_alpha_scissor_threshold(0.8f);
                material->set_next_pass(
                        createMaterial(original, texture, BeforeWater::No, false));
            }
        } else {
            material->set_transparency(Material::TRANSPARENCY_ALPHA);
        }
        break;
    case Model::Blend::None:
        if (original.opacity < 1) {
            material->set_transparency(Material::TRANSPARENCY_ALPHA);
        } else if (usesAlpha && original.cutoff > 0) {
            material->set_transparency(Material::TRANSPARENCY_ALPHA_SCISSOR);
            material->set_alpha_scissor_threshold(float(original.cutoff) / 255);
        }
        break;
    }
    if (original.twoSided)
        material->set_cull_mode(Material::CULL_DISABLED);
    if (!original.hidesWhatIsBehind)
        material->set_depth_draw_mode(Material::DEPTH_DRAW_DISABLED);
    return material;
}

// Our lava in place of the picture's. Null if the picture or the material is missing.
godot::Ref<godot::Material> createLavaMaterial(const godot::Ref<godot::Texture2D> &picture)
{
    const godot::Ref<godot::ShaderMaterial> original =
            godot::ResourceLoader::get_singleton()->load("res://lava_model.tres");
    if (picture.is_null() || original.is_null())
        return {};
    const godot::Ref<godot::ShaderMaterial> material = original->duplicate();
    material->set_shader_parameter("picture", picture);
    return material;
}

struct Surface
{
    godot::PackedVector3Array positions;
    godot::PackedVector3Array normals;
    godot::PackedVector2Array texturePlaces;
    godot::PackedInt32Array corners;
};

void append(Surface &surface, const Model::Part &part)
{
    const auto first = std::int32_t(surface.positions.size());
    for (const Model::Vertex &vertex : part.vertices) {
        surface.positions.push_back(toGodot(vertex.position));
        surface.normals.push_back(toGodot(vertex.normal));
        surface.texturePlaces.push_back({vertex.texturePlace[0], vertex.texturePlace[1]});
    }
    // Turning z around turns the model's anticlockwise into Godot's clockwise front.
    for (const std::uint16_t corner : part.corners)
        surface.corners.push_back(first + corner);
}

// While snow lies, the passes that lay it on leaves (leaf_snow.gdshader), set up but for the
// picture.
struct LeafSnow
{
    godot::Ref<godot::ShaderMaterial> bothSides;
    godot::Ref<godot::ShaderMaterial> oneSided;
};

// Leaves, needles and the like: pictures cut out by their alpha, or blended and seen from both
// sides. Glass has one side.
bool isLeafy(const Model::Material &material)
{
    if (material.alphaIsLight)
        return false;
    return (material.blend == Model::Blend::Alpha && material.twoSided)
            || (material.blend == Model::Blend::None && material.cutoff > 0);
}

// Adds the snow pass after the material's last one.
void addLeafSnow(godot::StandardMaterial3D &material, const godot::Ref<godot::Texture2D> &texture,
                 const LeafSnow &snow)
{
    const bool bothSides = material.get_cull_mode() == godot::BaseMaterial3D::CULL_DISABLED;
    const godot::Ref<godot::ShaderMaterial> pass =
            (bothSides ? snow.bothSides : snow.oneSided)->duplicate();
    pass->set_shader_parameter("albedo_texture", texture);
    if (material.get_transparency() == godot::BaseMaterial3D::TRANSPARENCY_ALPHA_SCISSOR)
        pass->set_shader_parameter("alpha_cut", material.get_alpha_scissor_threshold());
    // Blended leaves are sorted with it by distance, which is the same: it must come after them.
    pass->set_render_priority(1);
    godot::Ref<godot::Material> last = &material;
    while (last->get_next_pass().is_valid())
        last = last->get_next_pass();
    last->set_next_pass(pass);}

// The snow over a model where it stands (see makeSnowCover()), drawn with material; null if none
// lies on it.
godot::Ref<godot::ArrayMesh> createSnowMesh(const SnowCoverMesh &cover,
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

// Which snow cover an object gets: the same for the same model, standing the same way up at the
// same size.
using SnowKey = std::tuple<std::uint32_t, std::int32_t, std::int32_t, std::int32_t, std::int32_t>;

SnowKey snowKeyOf(const PlacedObject &object)
{
    const Placement placement = placementOf(object);
    // The world's up in the model's coordinates, and how many metres a unit of it is.
    const std::array<float, 3> up{placement.axes[0][1], placement.axes[1][1], placement.axes[2][1]};
    const float size = std::hypot(up[0], up[1], up[2]);
    const float metres = std::hypot(placement.axes[1][0], placement.axes[1][1],
                                    placement.axes[1][2]);
    if (size <= 0)
        return {object.model, 0, 1000, 0, std::int32_t(std::lround(metres * 20))};
    return {object.model, std::int32_t(std::lround(up[0] / size * 50)),
            std::int32_t(std::lround(up[1] / size * 50)),
            std::int32_t(std::lround(up[2] / size * 50)), std::int32_t(std::lround(metres * 20))};
}

// The model's solid parts as one surface, and its leaves as one for each picture, cut out by it,
// drawn into the sky-depth map with sky_height.gdshader: snow lies on the top of a tree, not on the
// leaves under it. Null if it has none of either.
godot::Ref<godot::ArrayMesh> createHeightMesh(const Model &model,
                                              const godot::Ref<godot::ShaderMaterial> &material,
                                              const TextureMap &textures)
{
    std::map<std::uint32_t, Surface> surfaces; // the leaves by their picture; 0 for the solid parts
    for (const Model::Part &part : model.parts) {
        if (part.material >= model.materials.size())
            continue;
        const Model::Material &look = model.materials[part.material];
        if (look.blend == Model::Blend::None && look.cutoff == 0 && look.opacity >= 1) {
            append(surfaces[0], part);
        } else if (isLeafy(look) && !look.textures.empty()
                   && textures.contains(look.textures.front())) {
            append(surfaces[look.textures.front()], part);
        }
    }
    if (surfaces.empty())
        return {};
    godot::Ref<godot::ArrayMesh> mesh;
    mesh.instantiate();
    for (const auto &[texture, surface] : surfaces) {
        godot::Array arrays;
        arrays.resize(godot::Mesh::ARRAY_MAX);
        arrays[godot::Mesh::ARRAY_VERTEX] = surface.positions;
        arrays[godot::Mesh::ARRAY_TEX_UV] = surface.texturePlaces;
        arrays[godot::Mesh::ARRAY_INDEX] = surface.corners;
        mesh->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays);
        godot::Ref<godot::ShaderMaterial> look = material;
        if (texture != 0) {
            look = material->duplicate();
            look->set_shader_parameter("picture", textures.at(texture));
            look->set_shader_parameter("alpha_cut", 0.5f);
        }
        mesh->surface_set_material(mesh->get_surface_count() - 1, look);
    }
    return mesh;
}

// Null if the model has nothing to draw. Adds the materials of lamps' covers, and of the glowing
// textures, to lampCovers. With onlyPart, just that part; otherwise all but the separate ones.
godot::Ref<godot::ArrayMesh> createMesh(std::uint32_t id, const Model &model,
                                        const std::vector<PlacedObject::TextureSwap> &swaps,
                                        const TextureMap &textures,
                                        const std::set<std::uint32_t> &glowing,
                                        PlacedObject::BeforeWater beforeWater,
                                        std::vector<godot::Ref<godot::StandardMaterial3D>> &lampCovers,
                                        const LeafSnow *leafSnow,
                                        std::optional<std::size_t> onlyPart = std::nullopt)
{
    // Parts with the same material and texture become one surface.
    std::map<std::pair<std::size_t, std::uint32_t>, Surface> surfaces;
    for (std::size_t i = 0; i < model.parts.size(); ++i) {
        const Model::Part &part = model.parts[i];
        if (part.corners.empty() || part.material >= model.materials.size()
            || (onlyPart ? i != *onlyPart : part.isSeparate))
            continue;
        const Model::Material &material = model.materials[part.material];
        std::uint32_t texture = material.textures.empty() ? 0 : material.textures.front();
        for (const PlacedObject::TextureSwap &swap : swaps) {
            if (swap.part == part.number)
                texture = swap.texture;
        }
        append(surfaces[{part.material, texture}], part);
    }
    if (surfaces.empty())
        return {};

    godot::Ref<godot::ArrayMesh> mesh;
    mesh.instantiate();
    for (auto &[key, surface] : surfaces) {
        if (mesh->get_surface_count() == MostSurfaces) {
            godot::UtilityFunctions::push_warning(godot::vformat(
                    "Model %d has more than %d surfaces; the rest aren't drawn", id, MostSurfaces));
            break;
        }
        godot::Array arrays;
        arrays.resize(godot::Mesh::ARRAY_MAX);
        arrays[godot::Mesh::ARRAY_VERTEX] = surface.positions;
        arrays[godot::Mesh::ARRAY_NORMAL] = surface.normals;
        arrays[godot::Mesh::ARRAY_TEX_UV] = surface.texturePlaces;
        arrays[godot::Mesh::ARRAY_INDEX] = surface.corners;
        mesh->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays);

        const auto found = textures.find(key.second);
        const godot::Ref<godot::Texture2D> texture =
                found == textures.end() ? godot::Ref<godot::Texture2D>() : found->second;
        const Model::Material &original = model.materials[key.first];
        godot::Ref<godot::Material> material;
        if (showsLava(key.second) && original.blend == Model::Blend::None)
            material = createLavaMaterial(texture);
        if (original.rustyPipe)
            material = godot::ResourceLoader::get_singleton()->load("res://rusty_pipe.tres");
        if (material.is_null()) {
            const bool isGlowing = glowing.contains(key.second) && !isLampCover(key.second);
            const bool isCover = isLampCover(key.second) || isGlowing;
            const auto standard = createMaterial(original, texture, beforeWater, isCover);
            if (isGlowing) // setLamps() lights it as strongly as a cover
                standard->set_emission(standard->get_emission() * (TextureGlow / CoverGlow));
            if (onlyPart && model.parts[*onlyPart].isOneSided) {
                // Every pass: two-sided parts near water get a second one.
                for (godot::Ref<godot::BaseMaterial3D> pass = standard; pass.is_valid();
                     pass = pass->get_next_pass())
                    pass->set_cull_mode(godot::BaseMaterial3D::CULL_BACK);
            }
            if (isCover)
                lampCovers.push_back(standard);
            if (leafSnow && !isCover && texture.is_valid() && isLeafy(original))
                addLeafSnow(*standard.ptr(), texture, *leafSnow);
            material = standard;
        }
        mesh->surface_set_material(mesh->get_surface_count() - 1, material);
    }
    return mesh;
}

godot::Transform3D transformOf(const PlacedObject &object, const godot::Vector3 &squareOrigin)
{
    // The model is drawn with z turned around, so its z axis is turned around too.
    const Placement placement = placementOf(object);
    godot::Basis basis;
    basis.set_column(0, toGodot(placement.axes[0]));
    basis.set_column(1, toGodot(placement.axes[1]));
    basis.set_column(2, -toGodot(placement.axes[2]));
    return {basis, toGodot(placement.origin) - squareOrigin};
}

std::array<float, 3> readLampColour(const ResourceDatabase &database, std::uint32_t texture)
{
    std::string error;
    const auto record = database.read(RecordType::ObjectTexture, texture, error);
    const auto file = record ? findTextureImage(RecordType::ObjectTexture, *record, error)
                             : std::nullopt;
    const auto image = file ? readTextureImage(RecordType::ObjectTexture, *file, error)
                            : std::nullopt;
    return lampColour(image.value_or(TextureImage())); // loading it to draw warns of errors
}

} // namespace

ObjectsToDraw readObjectModels(const ResourceDatabase &database, std::vector<PlacedObject> objects,
                               const ModelChanges &changes)
{
    ObjectsToDraw result;
    result.glowingTextures.insert(changes.glowingTextures.begin(), changes.glowingTextures.end());
    std::set<std::uint32_t> unreadable;
    std::set<std::uint32_t> textures;
    for (PlacedObject &object : objects) {
        if (unreadable.contains(object.model))
            continue;
        if (!result.models.contains(object.model)) {
            std::string error;
            const auto record = database.read(RecordType::Model, object.model, error);
            auto model = record ? readModel(*record, error) : std::nullopt;
            if (!model) {
                godot::UtilityFunctions::push_warning(
                        godot::vformat("Model %d can't be drawn: ", object.model)
                        + godot::String::utf8(error.c_str()));
                unreadable.insert(object.model);
                continue;
            }
            applyModelChanges(changes.parts, object.model, *model);
            separatePipes(object.model, *model);
            const auto addTextures = [&textures](const Model &added) {
                for (const Model::Material &material : added.materials) {
                    if (!material.textures.empty())
                        textures.insert(material.textures.front());
                }
            };
            addTextures(*model);
            // Most models have none, so it's no error if it can't be read.
            const auto simpleRecord = database.read(RecordType::LowDetailModel, object.model, error);
            auto simple = simpleRecord ? readModel(*simpleRecord, error) : std::nullopt;
            if (simple && canStandIn(*simple, *model)) {
                addTextures(*simple);
                result.simpleModels.emplace(object.model, std::move(*simple));
            }
            result.models.emplace(object.model, std::move(*model));
        }
        for (const PlacedObject::TextureSwap &swap : object.textures)
            textures.insert(swap.texture);
        result.objects.push_back(std::move(object));
    }
    result.textures.assign(textures.begin(), textures.end());
    for (const std::uint32_t texture : textures) {
        if (isLampCover(texture))
            result.lampColours[texture] = readLampColour(database, texture);
    }
    return result;
}

std::vector<godot::Ref<godot::ArrayMesh>> createObjectMeshes(const PlacedObject &object,
                                                             const ObjectsToDraw &objects,
                                                             const TextureMap &textures)
{
    const Model &model = objects.models.at(object.model);
    std::vector<godot::Ref<godot::StandardMaterial3D>> lampCovers; // dark, as by day
    const auto create = [&](std::optional<std::size_t> onlyPart) {
        return createMesh(object.model, model, object.textures, textures, objects.glowingTextures,
                          object.beforeWater, lampCovers, nullptr, onlyPart);
    };
    std::vector<godot::Ref<godot::ArrayMesh>> result;
    const auto whole = create(std::nullopt);
    if (whole.is_null())
        return result;
    result.push_back(whole);
    for (std::size_t i = 0; i < model.parts.size(); ++i) {
        const auto part = model.parts[i].isSeparate ? create(i) : godot::Ref<godot::ArrayMesh>();
        if (part.is_valid())
            result.push_back(part);
    }
    return result;
}

godot::Transform3D objectPlace(const PlacedObject &object)
{
    return transformOf(object, {});
}

void PlayfieldObjects::_bind_methods()
{
}

void PlayfieldObjects::addLampLights(const ObjectsToDraw &objects)
{
    std::map<std::uint32_t, std::vector<LampLight>> lamps;
    for (const auto &[id, model] : objects.models)
        lamps[id] = lampLightsOf(model);
    for (const PlacedObject &object : objects.objects) {
        const std::vector<LampLight> &lights = lamps.at(object.model);
        if (lights.empty())
            continue;
        const Placement placement = placementOf(object);
        for (const LampLight &lamp : lights) {
            const float side = std::sqrt(lamp.area) * object.scale;
            auto *light = memnew(godot::OmniLight3D);
            light->set_position(toGodot(placement.apply(lamp.position)));
            light->set_color(workingColour(color(objects.lampColours.at(lamp.texture))));
            light->set_param(godot::Light3D::PARAM_RANGE, LeastLampRange + LampRange * side);
            light->set_shadow(true);
            light->set_enable_distance_fade(true);
            light->set_distance_fade_begin(LampLimit);
            light->set_distance_fade_length(LampLimit / 5);
            light->set_distance_fade_shadow(LampShadowLimit);
            light->hide();
            add_child(light);
            m_lamps.push_back({light, LampEnergy * side});
        }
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
    for (const auto &cover : m_lampCovers)
        cover->set_emission_energy_multiplier(CoverGlow * light);
}

void PlayfieldObjects::load(const ObjectsToDraw &objects, const TextureMap &textures,
                            const godot::Ref<godot::Texture2D> &snowFree)
{
    addLampLights(objects);

    // While snow lies: a snow cover over each object, snow on leaves, and the height pass for the
    // sky-depth map.
    auto *loader = godot::ResourceLoader::get_singleton();
    godot::Ref<godot::ShaderMaterial> heightMaterial;
    std::map<SnowKey, godot::Ref<godot::ArrayMesh>> snowMeshes; // null where none lies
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
        for (const PlacedObject &object : objects.objects) {
            const SnowKey key = snowKeyOf(object);
            if (making.contains(key) || !objects.models.contains(object.model))
                continue;
            const Placement placement = placementOf(object);
            const std::array<float, 3> up{placement.axes[0][1], placement.axes[1][1],
                                          placement.axes[2][1]};
            const float metres = std::hypot(placement.axes[1][0], placement.axes[1][1],
                                            placement.axes[1][2]);
            making.emplace(key, std::async(std::launch::async, makeSnowCover,
                                           std::cref(objects.models.at(object.model)), up,
                                           metres));
        }
        for (auto &[key, cover] : making)
            snowMeshes.emplace(key, createSnowMesh(cover.get(), snow));
    }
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
            const SnowKey key = snowKeyOf(objects.objects[i]);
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
                copies->set_instance_transform(std::int32_t(m),
                                               transformOf(objects.objects[members[m]], origin));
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


    using Swaps = std::vector<std::pair<std::uint32_t, std::uint32_t>>;
    using Key = std::tuple<std::uint32_t, Swaps, PlacedObject::BeforeWater>;
    struct Shape
    {
        godot::Ref<godot::ArrayMesh> mesh; // null if there is nothing to draw
        godot::Ref<godot::ArrayMesh> farMesh; // the same one if the game has no simpler model
        std::vector<godot::Ref<godot::ArrayMesh>> separateMeshes; // one for each separate part
        std::vector<godot::Ref<godot::ArrayMesh>> farSeparateMeshes; // none with a simpler model
        godot::Ref<godot::ArrayMesh> heightMesh; // for the sky-depth map, while snow lies
        float radius = 0;
    };
    std::map<Key, Shape> shapes;
    const auto keyOf = [](const ObjectGroup &group) {
        Key key{group.model, {}, group.beforeWater};
        for (const PlacedObject::TextureSwap &swap : group.textures)
            std::get<1>(key).emplace_back(swap.part, swap.texture);
        return key;
    };
    const auto shapeOf = [&](const Key &key, const ObjectGroup &group) -> const Shape & {
        const auto [found, added] = shapes.try_emplace(key);
        Shape &shape = found->second;
        if (!added)
            return shape;
        shape.mesh = createMesh(group.model, objects.models.at(group.model), group.textures,
                                textures, objects.glowingTextures, group.beforeWater,
                                m_lampCovers, leafSnow);
        shape.farMesh = shape.mesh;
        if (shape.mesh.is_null())
            return shape;
        const Model &model = objects.models.at(group.model);
        if (heightMaterial.is_valid())
            shape.heightMesh = createHeightMesh(model, heightMaterial, textures);
        for (std::size_t i = 0; i < model.parts.size(); ++i) {
            if (!model.parts[i].isSeparate)
                continue;
            const auto mesh = createMesh(group.model, model, group.textures, textures,
                                         objects.glowingTextures, group.beforeWater, m_lampCovers,
                                         leafSnow, i);
            if (mesh.is_valid())
                shape.separateMeshes.push_back(mesh);
        }
        shape.farSeparateMeshes = shape.separateMeshes;
        shape.radius = float(shape.mesh->get_aabb().get_size().length()) / 2;
        // Swapped textures count the full model's parts, so they can't be put on a simpler one.
        const auto simple = objects.simpleModels.find(group.model);
        if (simple != objects.simpleModels.end() && group.textures.empty()
            && shape.radius <= LargestSimple) {
            const auto mesh = createMesh(group.model, simple->second, {}, textures,
                                         objects.glowingTextures, group.beforeWater, m_lampCovers,
                                         leafSnow);
            if (mesh.is_valid()) {
                shape.farMesh = mesh;
                shape.farSeparateMeshes.clear();
            }
        }
        return shape;
    };
    const auto largestIn = [&objects](const ObjectGroup &group) {
        float largest = 0;
        for (const std::size_t i : group.objects) {
            const PlacedObject &object = objects.objects[i];
            largest = std::max(largest, object.scale * std::max(object.stretch, 1.0f));
        }
        return largest;
    };
    const auto addCopies = [&](const ObjectGroup &group, const godot::Ref<godot::ArrayMesh> &mesh,
                               float square) {
        const godot::Vector3 origin((float(group.column) + 0.5f) * square, 0,
                                    -(float(group.row) + 0.5f) * square);
        godot::Ref<godot::MultiMesh> copies;
        copies.instantiate();
        copies->set_transform_format(godot::MultiMesh::TRANSFORM_3D);
        copies->set_mesh(mesh);
        copies->set_instance_count(std::int32_t(group.objects.size()));
        for (std::size_t i = 0; i < group.objects.size(); ++i)
            copies->set_instance_transform(
                    std::int32_t(i), transformOf(objects.objects[group.objects[i]], origin));
        auto *instance = memnew(godot::MultiMeshInstance3D);
        instance->set_multimesh(copies);
        instance->set_position(origin);
        add_child(instance);
        return instance;
    };
    // The separate parts' meshes, inside the object's node, at the same places. Call it once the
    // node knows when it shows: visibility ranges aren't passed on to children.
    const auto addSeparate = [](godot::MultiMeshInstance3D *instance,
                                const std::vector<godot::Ref<godot::ArrayMesh>> &meshes) {
        const godot::NodePath parent = instance->get_visibility_parent();
        for (const godot::Ref<godot::ArrayMesh> &mesh : meshes) {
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
    for (const ObjectGroup &group : groupObjects(objects.objects, FarSquare)) {
        const Key key = keyOf(group);
        const Shape &shape = shapeOf(key, group);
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

    for (const ObjectGroup &group : groupObjects(objects.objects, Square)) {
        const Key key = keyOf(group);
        const Shape &shape = shapeOf(key, group);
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

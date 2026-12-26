// SPDX-License-Identifier: GPL-3.0-only
#include "object_look.h"

#include "godot_colour.h"
#include "imported_data.h"
#include "lamp.h"
#include "original_texture.h"
#include "packed_bytes.h"
#include "pipe.h"
#include "playfield_ground.h"
#include "resource_database.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <optional>
#include <utility>

namespace neweden {

namespace {

// Radius in metres. The simpler models of larger things, such as rocks and buildings, look different
// enough to notice when they change.
constexpr float LargestSimple = 15;
constexpr std::int64_t MostSurfaces = 256; // in one Godot mesh

// Lamps at night. A cover's light grows with its side: the root of its area.
constexpr float CoverGlow = 2.5f; // times its picture
constexpr float TextureGlow = 1.25f; // times its picture, for glowing textures: half (Joe)
constexpr float LampEnergy = 7; // for each metre of the side
constexpr float LeastLampRange = 16; // metres
constexpr float LampRange = 8; // metres more for each metre of the side
constexpr float LampLimit = 250; // metres; farther lamps only show their covers
constexpr float LampShadowLimit = 80; // metres

// Metadata of a mesh
constexpr const char *FarMesh = "far_mesh";
constexpr const char *Shape = "shape"; // as packShape() makes it
constexpr const char *ShapeTextures = "shape_textures"; // by their ids

// Metadata of a material, where it isn't what the material itself suggests
constexpr const char *CatchesSnow = "catches_snow";
constexpr const char *CanBeCutOut = "can_be_cut_out";

using Material = godot::BaseMaterial3D;

// The game's y is up and its z points north; Godot's z points south.
godot::Vector3 toGodot(const std::array<float, 3> &v)
{
    return {v[0], v[1], -v[2]};
}

std::array<float, 3> fromGodot(const godot::Vector3 &v)
{
    return {float(v.x), float(v.y), float(-v.z)};
}

godot::Color color(const std::array<float, 3> &rgb, float alpha = 1)
{
    return {rgb[0], rgb[1], rgb[2], alpha};
}

bool isBlended(const Material &material)
{
    return material.get_transparency() == Material::TRANSPARENCY_ALPHA
            && material.get_blend_mode() == Material::BLEND_MODE_MIX;
}

bool hasBothSides(const Material &material)
{
    return material.get_cull_mode() == Material::CULL_DISABLED;
}

bool seemsToCatchSnow(const Material &material)
{
    return material.get_transparency() == Material::TRANSPARENCY_ALPHA_SCISSOR
            || (isBlended(material) && hasBothSides(material));
}

bool seemsToBeCutOut(const Material &material)
{
    return isBlended(material) && hasBothSides(material) && material.get_albedo().a >= 1;
}

godot::Ref<godot::StandardMaterial3D> createMaterial(const Model::Material &original,
                                                     const godot::Ref<godot::Texture2D> &texture,
                                                     bool isCover, bool isOneSided)
{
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
    if (isCover && texture.is_valid()) { // PlayfieldObjects::setLamps() lights it
        material->set_feature(Material::FEATURE_EMISSION, true);
        material->set_emission(workingColour(color(original.emissive)));
        material->set_emission_operator(Material::EMISSION_OP_MULTIPLY);
        material->set_texture(Material::TEXTURE_EMISSION, texture);
        material->set_emission_energy_multiplier(0);
        material->set_meta(NightGlow, CoverGlow);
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
        material->set_transparency(Material::TRANSPARENCY_ALPHA);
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
    if (isOneSided)
        material->set_cull_mode(Material::CULL_BACK);
    else if (original.twoSided)
        material->set_cull_mode(Material::CULL_DISABLED);
    if (!original.hidesWhatIsBehind)
        material->set_depth_draw_mode(Material::DEPTH_DRAW_DISABLED);

    const bool isCutOut = original.blend == Model::Blend::Alpha && original.twoSided
            && original.opacity >= 1;
    if (isCutOut != seemsToBeCutOut(**material))
        material->set_meta(CanBeCutOut, isCutOut);
    if (isLeafy(original) != seemsToCatchSnow(**material))
        material->set_meta(CatchesSnow, isLeafy(original));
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

bool hasFaces(const Model &model, const Model::Part &part)
{
    return !part.corners.empty() && part.material < model.materials.size();
}

// Null if the model has nothing to draw. With onlyPart, just that part; otherwise all but the
// separate ones.
godot::Ref<godot::Mesh> createMesh(std::uint32_t id, const Model &model,
                                   const std::vector<PlacedObject::TextureSwap> &swaps,
                                   const TextureMap &textures,
                                   const std::set<std::uint32_t> &glowing,
                                   std::optional<std::size_t> onlyPart = std::nullopt)
{
    // Parts with the same material and texture become one surface.
    std::map<std::pair<std::size_t, std::uint32_t>, Surface> surfaces;
    for (std::size_t i = 0; i < model.parts.size(); ++i) {
        const Model::Part &part = model.parts[i];
        if (!hasFaces(model, part) || (onlyPart ? i != *onlyPart : part.isSeparate))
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
            const auto standard =
                    createMaterial(original, texture, isLampCover(key.second) || isGlowing,
                                   onlyPart && model.parts[*onlyPart].isOneSided);
            if (isGlowing) // it's lit as strongly as a cover
                standard->set_emission(standard->get_emission() * (TextureGlow / CoverGlow));
            material = standard;
        }
        mesh->surface_set_material(mesh->get_surface_count() - 1, material);
    }
    return mesh;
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

// What a material of a scene lets through, as a model's would say it.
Model::Material readMaterial(const godot::Ref<godot::Material> &material, TextureMap &textures)
{
    Model::Material result;
    const godot::Ref<Material> base = material;
    if (base.is_null())
        return result; // a shader's own: taken as solid
    result.opacity = base->get_albedo().a;
    result.twoSided = hasBothSides(**base);
    result.hidesWhatIsBehind = base->get_depth_draw_mode() != Material::DEPTH_DRAW_DISABLED;
    if (base->get_transparency() == Material::TRANSPARENCY_ALPHA)
        result.blend = base->get_blend_mode() == Material::BLEND_MODE_ADD ? Model::Blend::Add
                                                                         : Model::Blend::Alpha;
    else if (base->get_transparency() != Material::TRANSPARENCY_DISABLED)
        result.cutoff = std::uint8_t(
                std::clamp(base->get_alpha_scissor_threshold() * 255, 1.0f, 255.0f));
    const godot::Ref<godot::Texture2D> texture = base->get_texture(Material::TEXTURE_ALBEDO);
    if (texture.is_valid()) {
        const auto id = std::uint32_t(textures.size() + 1);
        textures[id] = texture;
        result.textures.push_back(id);
    }
    return result;
}

// Adds the mesh's triangles to the model.
void readShape(const godot::Mesh &mesh, bool isSeparate, Model &model, TextureMap &textures)
{
    constexpr std::size_t MostCorners = 65535; // of a part, whose corners are 16-bit numbers
    for (std::int32_t surface = 0; surface < mesh.get_surface_count(); ++surface) {
        const godot::Array arrays = mesh.surface_get_arrays(surface);
        if (arrays.size() < godot::Mesh::ARRAY_MAX)
            continue;
        const godot::PackedVector3Array positions = arrays[godot::Mesh::ARRAY_VERTEX];
        const godot::PackedVector2Array places = arrays[godot::Mesh::ARRAY_TEX_UV];
        const godot::PackedInt32Array corners = arrays[godot::Mesh::ARRAY_INDEX];
        const std::int64_t count = corners.is_empty() ? positions.size() : corners.size();
        const std::size_t material = model.materials.size();
        model.materials.push_back(readMaterial(mesh.surface_get_material(surface), textures));
        for (std::int64_t i = 0; i + 2 < count; i += 3) {
            if (i == 0 || model.parts.back().corners.size() + 3 > MostCorners) {
                Model::Part &part = model.parts.emplace_back();
                part.material = material;
                part.isSeparate = isSeparate;
            }
            Model::Part &part = model.parts.back();
            for (std::int64_t c = i; c < i + 3; ++c) {
                const std::int64_t vertex = corners.is_empty() ? c : corners[c];
                part.corners.push_back(std::uint16_t(part.vertices.size()));
                Model::Vertex &added = part.vertices.emplace_back();
                added.position = fromGodot(positions[vertex]);
                if (vertex < places.size())
                    added.texturePlace = {float(places[vertex].x), float(places[vertex].y)};
            }
        }
    }
}

godot::Ref<godot::Mesh> dress(const DressedMesh &dressed)
{
    return withMaterials(dressed.mesh,
                         [&dressed](std::int32_t surface, const godot::Ref<godot::Material> &) {
                             return std::size_t(surface) < dressed.materials.size()
                                     ? dressed.materials[std::size_t(surface)]
                                     : godot::Ref<godot::Material>();
                         });
}

} // namespace

bool isLeafy(const Model::Material &material)
{
    if (material.alphaIsLight)
        return false;
    return (material.blend == Model::Blend::Alpha && material.twoSided)
            || (material.blend == Model::Blend::None && material.cutoff > 0);
}

bool catchesSnow(const Material &material)
{
    return material.has_meta(CatchesSnow) ? bool(material.get_meta(CatchesSnow))
                                          : seemsToCatchSnow(material);
}

bool canBeCutOut(const Material &material)
{
    return material.has_meta(CanBeCutOut) ? bool(material.get_meta(CanBeCutOut))
                                          : seemsToBeCutOut(material);
}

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

std::string lookName(const PlacedObject &object)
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

ObjectLook createObjectLook(const PlacedObject &object, const ObjectsToDraw &objects,
                            const TextureMap &textures)
{
    const Model &model = objects.models.at(object.model);
    const auto create = [&](const Model &from, std::optional<std::size_t> onlyPart = std::nullopt) {
        return createMesh(object.model, from, object.textures, textures, objects.glowingTextures,
                          onlyPart);
    };
    ObjectLook look;
    look.shape = std::make_shared<const Model>(model);
    for (const Model::Material &material : model.materials) {
        if (!isLeafy(material) || material.textures.empty())
            continue;
        const auto found = textures.find(material.textures.front());
        if (found != textures.end())
            look.textures.insert(*found);
    }
    look.mesh = create(model);
    if (look.mesh.is_null())
        return look;
    for (std::size_t i = 0; i < model.parts.size(); ++i) {
        const auto part = model.parts[i].isSeparate ? create(model, i) : godot::Ref<godot::Mesh>();
        if (part.is_valid())
            look.parts.push_back(part);
    }
    // Swapped textures count the full model's parts, so they can't be put on a simpler one.
    const auto simple = objects.simpleModels.find(object.model);
    if (simple != objects.simpleModels.end() && object.textures.empty()
        && look.mesh->get_aabb().get_size().length() / 2 <= LargestSimple)
        look.farMesh = create(simple->second);
    return look;
}

std::vector<godot::OmniLight3D *> createLamps(const PlacedObject &object,
                                              const ObjectsToDraw &objects)
{
    std::vector<godot::OmniLight3D *> lamps;
    for (const LampLight &lamp : lampLightsOf(objects.models.at(object.model))) {
        const float side = std::sqrt(lamp.area) * object.scale;
        auto *light = memnew(godot::OmniLight3D);
        light->set_position(toGodot(lamp.position));
        light->set_color(workingColour(color(objects.lampColours.at(lamp.texture))));
        light->set_param(godot::Light3D::PARAM_ENERGY, LampEnergy * side);
        light->set_param(godot::Light3D::PARAM_RANGE, LeastLampRange + LampRange * side);
        light->set_shadow(true);
        light->set_enable_distance_fade(true);
        light->set_distance_fade_begin(LampLimit);
        light->set_distance_fade_length(LampLimit / 5);
        light->set_distance_fade_shadow(LampShadowLimit);
        light->add_to_group(NightLights, true);
        lamps.push_back(light);
    }
    return lamps;
}

Scenery createScenery(const ObjectsToDraw &objects, const TextureMap &textures)
{
    Scenery scenery;
    std::map<std::string, std::size_t> looks;
    std::vector<std::uint32_t> models; // of each look
    for (const PlacedObject &object : objects.objects) {
        const auto [look, isNew] = looks.try_emplace(lookName(object), scenery.looks.size());
        if (isNew) {
            scenery.looks.push_back(createObjectLook(object, objects, textures));
            models.push_back(object.model);
        }
        scenery.objects.push_back({look->second, placementOf(object), BeforeWater::No});
        const godot::Transform3D place = toTransform(scenery.objects.back().placement);
        for (godot::OmniLight3D *lamp : createLamps(object, objects)) {
            lamp->set_position(place.xform(lamp->get_position()));
            scenery.lamps.push_back(lamp);
        }
    }
    orderLooks(scenery,
               [&models](std::size_t a, std::size_t b) { return models[a] < models[b]; });
    return scenery;
}

void orderLooks(Scenery &scenery, const std::function<bool(std::size_t, std::size_t)> &before)
{
    std::vector<std::size_t> order(scenery.looks.size());
    std::iota(order.begin(), order.end(), std::size_t(0));
    std::ranges::stable_sort(order, before);
    std::vector<ObjectLook> looks;
    std::vector<std::size_t> places(order.size());
    for (const std::size_t old : order) {
        places[old] = looks.size();
        looks.push_back(std::move(scenery.looks[old]));
    }
    scenery.looks = std::move(looks);
    for (LaidObject &object : scenery.objects)
        object.look = places[object.look];
}

void describe(const ObjectLook &look)
{
    if (look.mesh.is_null() || !look.shape)
        return;
    if (look.farMesh.is_valid())
        look.mesh->set_meta(FarMesh, look.farMesh);
    look.mesh->set_meta(Shape, toPacked(packShape(*look.shape)));
    // In a fixed order, so that importing again makes the same file.
    const std::map<std::uint32_t, godot::Ref<godot::Texture2D>> ordered(look.textures.begin(),
                                                                       look.textures.end());
    godot::Dictionary textures;
    for (const auto &[id, texture] : ordered)
        textures[id] = texture;
    if (!textures.is_empty())
        look.mesh->set_meta(ShapeTextures, textures);
}

ObjectLook readLook(const std::vector<DressedMesh> &meshes)
{
    ObjectLook look;
    const DressedMesh &first = meshes.front();
    look.mesh = dress(first);
    for (std::size_t i = 1; i < meshes.size(); ++i)
        look.parts.push_back(dress(meshes[i]));

    const bool isDressed = std::ranges::any_of(
            meshes, [](const DressedMesh &one) { return !one.materials.empty(); });
    if (!isDressed && first.mesh->has_meta(Shape)) {
        const godot::PackedByteArray packed = first.mesh->get_meta(Shape);
        const auto shape = unpackShape(bytesOf(packed));
        // Not if somebody took a part away.
        if (shape
            && std::size_t(std::ranges::count_if(shape->parts,
                                                 [&](const Model::Part &part) {
                                                     return part.isSeparate && hasFaces(*shape, part);
                                                 }))
                    == look.parts.size()) {
            look.shape = std::make_shared<const Model>(std::move(*shape));
            if (first.mesh->has_meta(FarMesh))
                look.farMesh = first.mesh->get_meta(FarMesh);
            const godot::Dictionary textures =
                    first.mesh->get_meta(ShapeTextures, godot::Dictionary());
            const godot::Array ids = textures.keys();
            for (std::int64_t i = 0; i < ids.size(); ++i)
                look.textures[std::uint32_t(std::int64_t(ids[i]))] = textures[ids[i]];
            return look;
        }
    }
    auto shape = std::make_shared<Model>();
    readShape(**look.mesh, false, *shape, look.textures);
    for (const godot::Ref<godot::Mesh> &part : look.parts)
        readShape(**part, true, *shape, look.textures);
    look.shape = std::move(shape);
    return look;
}

godot::Transform3D toTransform(const Placement &placement)
{
    // The model is drawn with z turned around, so its z axis is turned around too.
    godot::Basis basis;
    basis.set_column(0, toGodot(placement.axes[0]));
    basis.set_column(1, toGodot(placement.axes[1]));
    basis.set_column(2, -toGodot(placement.axes[2]));
    return {basis, toGodot(placement.origin)};
}

Placement toPlacement(const godot::Transform3D &transform)
{
    Placement placement;
    placement.axes = {fromGodot(transform.basis.get_column(0)),
                      fromGodot(transform.basis.get_column(1)),
                      fromGodot(-transform.basis.get_column(2))};
    placement.origin = fromGodot(transform.origin);
    return placement;
}

godot::Ref<godot::Mesh> withMaterials(
        const godot::Ref<godot::Mesh> &mesh,
        const std::function<godot::Ref<godot::Material>(
                std::int32_t surface, const godot::Ref<godot::Material> &own)> &change)
{
    std::vector<godot::Ref<godot::Material>> materials;
    bool isChanged = false;
    for (std::int32_t i = 0; i < mesh->get_surface_count(); ++i) {
        const godot::Ref<godot::Material> own = mesh->surface_get_material(i);
        const godot::Ref<godot::Material> changed = change(i, own);
        isChanged = isChanged || changed.is_valid();
        materials.push_back(changed.is_valid() ? changed : own);
    }
    if (!isChanged)
        return mesh;
    godot::Ref<godot::ArrayMesh> copy = mesh;
    if (copy.is_valid()) {
        copy = copy->duplicate();
    } else { // such as a box that somebody added
        copy.instantiate();
        for (std::int32_t i = 0; i < mesh->get_surface_count(); ++i)
            copy->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES,
                                          mesh->surface_get_arrays(i));
    }
    for (std::size_t i = 0; i < materials.size(); ++i)
        copy->surface_set_material(std::int32_t(i), materials[i]);
    return copy;
}

} // namespace neweden

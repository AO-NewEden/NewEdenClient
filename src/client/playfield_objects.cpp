// SPDX-License-Identifier: GPL-3.0-only
#include "playfield_objects.h"

#include "object_layout.h"
#include "playfield_ground.h"
#include "resource_database.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <set>
#include <string>
#include <tuple>
#include <utility>

namespace neweden {

namespace {

constexpr float Square = 128; // metres; objects in one are drawn together
constexpr std::int64_t MostSurfaces = 256; // in one Godot mesh

// How far away a model of this size still shows, in metres. A first guess, until there are levels
// of detail.
float visibleUpTo(float radius)
{
    return std::min(150 + 60 * radius, 6000.0f);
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
                                                     const godot::Ref<godot::Texture2D> &texture)
{
    using Material = godot::BaseMaterial3D;
    godot::Ref<godot::StandardMaterial3D> material;
    material.instantiate();
    material->set_albedo(color(original.diffuse, original.opacity));
    material->set_roughness(0.85f);
    if (texture.is_valid()) {
        material->set_texture(Material::TEXTURE_ALBEDO, texture);
        material->set_texture_filter(Material::TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC);
    }
    // The emissive colour isn't drawn, as in MAO: whole lamp posts carry a full white one, though
    // only their covers should look lit.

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
    if (original.twoSided)
        material->set_cull_mode(Material::CULL_DISABLED);
    if (!original.hidesWhatIsBehind)
        material->set_depth_draw_mode(Material::DEPTH_DRAW_DISABLED);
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

// Null if the model has nothing to draw.
godot::Ref<godot::ArrayMesh> createMesh(std::uint32_t id, const Model &model,
                                        const std::vector<PlacedObject::TextureSwap> &swaps,
                                        const TextureMap &textures)
{
    // Parts with the same material and texture become one surface.
    std::map<std::pair<std::size_t, std::uint32_t>, Surface> surfaces;
    for (const Model::Part &part : model.parts) {
        if (part.corners.empty() || part.material >= model.materials.size())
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
        mesh->surface_set_material(
                mesh->get_surface_count() - 1,
                createMaterial(model.materials[key.first],
                               found == textures.end() ? godot::Ref<godot::Texture2D>()
                                                       : found->second));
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

} // namespace

ObjectsToDraw readObjectModels(const ResourceDatabase &database,
                               std::vector<PlacedObject> objects)
{
    ObjectsToDraw result;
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
            for (const Model::Material &material : model->materials) {
                if (!material.textures.empty())
                    textures.insert(material.textures.front());
            }
            result.models.emplace(object.model, std::move(*model));
        }
        for (const PlacedObject::TextureSwap &swap : object.textures)
            textures.insert(swap.texture);
        result.objects.push_back(std::move(object));
    }
    result.textures.assign(textures.begin(), textures.end());
    return result;
}

void PlayfieldObjects::_bind_methods()
{
}

void PlayfieldObjects::load(const ObjectsToDraw &objects, const TextureMap &textures)
{
    using Key = std::tuple<std::uint32_t, std::vector<std::pair<std::uint32_t, std::uint32_t>>>;
    std::map<Key, godot::Ref<godot::ArrayMesh>> meshes; // null if there is nothing to draw

    for (const ObjectGroup &group : groupObjects(objects.objects, Square)) {
        Key key{group.model, {}};
        for (const PlacedObject::TextureSwap &swap : group.textures)
            std::get<1>(key).emplace_back(swap.part, swap.texture);
        auto mesh = meshes.find(key);
        if (mesh == meshes.end())
            mesh = meshes.emplace(key, createMesh(group.model, objects.models.at(group.model),
                                                  group.textures, textures))
                           .first;
        if (mesh->second.is_null())
            continue;

        const godot::Vector3 origin((float(group.column) + 0.5f) * Square, 0,
                                    -(float(group.row) + 0.5f) * Square);
        godot::Ref<godot::MultiMesh> copies;
        copies.instantiate();
        copies->set_transform_format(godot::MultiMesh::TRANSFORM_3D);
        copies->set_mesh(mesh->second);
        copies->set_instance_count(std::int32_t(group.objects.size()));
        float largest = 0; // of the copies' sizes
        for (std::size_t i = 0; i < group.objects.size(); ++i) {
            const PlacedObject &object = objects.objects[group.objects[i]];
            copies->set_instance_transform(std::int32_t(i), transformOf(object, origin));
            largest = std::max(largest, object.scale * std::max(object.stretch, 1.0f));
        }

        auto *instance = memnew(godot::MultiMeshInstance3D);
        instance->set_multimesh(copies);
        instance->set_position(origin);
        // Measured from the square's middle, so half its diagonal more.
        const float radius = mesh->second->get_aabb().get_size().length() / 2 * largest;
        instance->set_visibility_range_end(visibleUpTo(radius) + Square * 0.71f);
        instance->set_visibility_range_end_margin(10);
        add_child(instance);
    }
}

} // namespace neweden

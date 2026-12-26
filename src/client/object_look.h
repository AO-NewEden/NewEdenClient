// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "model.h"
#include "model_changes.h"
#include "object_layout.h"
#include "placed_objects.h"

#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/light3d.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/omni_light3d.hpp>
#include <godot_cpp/classes/texture2d.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace neweden {

class ResourceDatabase;

using TextureMap = std::unordered_map<std::uint32_t, godot::Ref<godot::Texture2D>>;

// Lights in this Godot group are lamps: they are off by day.
inline constexpr const char *NightLights = "night_lights";

// Materials with this metadata glow at night, as many times as bright as their emission says. By day
// their emission has no energy.
inline constexpr const char *NightGlow = "night_glow";

// What an object looks like, whether it comes from the game's files or from a scene.
struct ObjectLook
{
    godot::Ref<godot::Mesh> mesh; // null if there is nothing to draw
    std::vector<godot::Ref<godot::Mesh>> parts; // drawn at the same place, as meshes of their own
    godot::Ref<godot::Mesh> farMesh; // a simpler one for all of it, far away; null if there is none
    std::shared_ptr<const Model> shape; // of all of it, for the water around it and the snow on it
    TextureMap textures; // the pictures of the shape's leaves, by the ids that its materials have
};

struct Scenery
{
    std::vector<ObjectLook> looks;
    std::vector<LaidObject> objects;
    std::vector<godot::Light3D *> lamps; // in no tree; what takes them has to delete them
};

// A playfield's objects with the models they use, from the game's files.
struct ObjectsToDraw
{
    std::vector<PlacedObject> objects;
    std::map<std::uint32_t, Model> models;
    std::map<std::uint32_t, Model> simpleModels; // the game's own, to draw far away; not for all
    std::vector<std::uint32_t> textures; // every ObjectTexture the models and swaps use
    std::map<std::uint32_t, std::array<float, 3>> lampColours; // by the lamps' cover texture
    std::set<std::uint32_t> glowingTextures; // light up at night, like lamps' covers
};

// Reads the models of the objects, with the changes to their parts. Objects whose model can't be
// read are left out, with a warning.
ObjectsToDraw readObjectModels(const ResourceDatabase &database, std::vector<PlacedObject> objects,
                               const ModelChanges &changes);

// The same for objects that have the same look, and fit for a file: the model, and a number for the
// textures that the object has in place of the model's own.
std::string lookName(const PlacedObject &object);

// Textures has to hold every texture that objects lists.
ObjectLook createObjectLook(const PlacedObject &object, const ObjectsToDraw &objects,
                            const TextureMap &textures);

// The object's lamps, in its own coordinates, fully lit and in the group NightLights. The caller has to
// delete them.
std::vector<godot::OmniLight3D *> createLamps(const PlacedObject &object,
                                              const ObjectsToDraw &objects);

// All of it, for a playfield that isn't imported.
Scenery createScenery(const ObjectsToDraw &objects, const TextureMap &textures);

// Puts the looks into another order. Before says whether the first of two numbers of looks comes before
// the second.
void orderLooks(Scenery &scenery, const std::function<bool(std::size_t, std::size_t)> &before);

// Writes what else belongs to the look onto its mesh, so that it's saved with it.
void describe(const ObjectLook &look);

// A mesh of a scene, and the materials that it has there in place of its own; null for its own.
struct DressedMesh
{
    godot::Ref<godot::Mesh> mesh;
    std::vector<godot::Ref<godot::Material>> materials; // one for each surface, or none at all
};

// The look of an object in a scene. Its first mesh may be one that describe() wrote on; what's missing
// is worked out from the meshes.
ObjectLook readLook(const std::vector<DressedMesh> &meshes);

// Where an object is drawn, and what it was placed as.
godot::Transform3D toTransform(const Placement &placement);
Placement toPlacement(const godot::Transform3D &transform);

// The mesh with other materials. Change is asked for each surface's; it returns null to keep it. Returns
// the mesh itself if all are kept.
godot::Ref<godot::Mesh> withMaterials(
        const godot::Ref<godot::Mesh> &mesh,
        const std::function<godot::Ref<godot::Material>(
                std::int32_t surface, const godot::Ref<godot::Material> &own)> &change);

// Leaves, needles and the like: pictures cut out by their alpha, or blended and seen from both
// sides. Glass has one side.
bool isLeafy(const Model::Material &material);

// The same for a material to draw with: whether snow lies on it.
bool catchesSnow(const godot::BaseMaterial3D &material);

// Whether it's blended, but may be cut out instead where it's drawn before the water.
bool canBeCutOut(const godot::BaseMaterial3D &material);

} // namespace neweden

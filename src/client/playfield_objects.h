// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "model.h"
#include "placed_objects.h"
#include "model_changes.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/omni_light3d.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/texture2d.hpp>

#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <unordered_map>
#include <vector>

namespace neweden {

class ResourceDatabase;

// A playfield's objects with the models they use.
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

// The meshes that an object is drawn with by day, with their materials: first the model's own, then
// one for each of its separate parts. Empty if it has nothing to draw. Textures has to hold every
// texture that objects lists.
std::vector<godot::Ref<godot::ArrayMesh>> createObjectMeshes(
        const PlacedObject &object, const ObjectsToDraw &objects,
        const std::unordered_map<std::uint32_t, godot::Ref<godot::Texture2D>> &textures);

// Where those meshes stand in the playfield.
godot::Transform3D objectPlace(const PlacedObject &object);

// Draws a playfield's placed objects. Copies of a model that stand near each other are drawn
// together, and disappear together in the distance: the bigger the model, the farther away. Those
// that show from far away are drawn in larger groups there, with a simpler model if the game has one.
class PlayfieldObjects : public godot::Node3D
{
    GDCLASS(PlayfieldObjects, godot::Node3D)

public:
    // Textures has to hold every texture that objects lists. The lamps are off at first. With a
    // snow-free map from createSnowTexture(), snow lies on the objects: each gets a snow cover (see
    // makeSnowCover()), and their solid parts are drawn into the sky-depth map (see SkyDepth).
    void load(const ObjectsToDraw &objects,
              const std::unordered_map<std::uint32_t, godot::Ref<godot::Texture2D>> &textures,
              const godot::Ref<godot::Texture2D> &snowFree = {});

    // How bright the lamps are, from 0 to 1.
    void setLamps(float light);

protected:
    static void _bind_methods();

private:
    struct Lamp
    {
        godot::OmniLight3D *light = nullptr;
        float energy = 0; // when it's fully on
    };

    void addLampLights(const ObjectsToDraw &objects);

    std::vector<Lamp> m_lamps;
    std::vector<godot::Ref<godot::StandardMaterial3D>> m_lampCovers;
    float m_lampLight = 0;
};

} // namespace neweden

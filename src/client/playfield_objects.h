// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "model.h"
#include "placed_objects.h"

#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/texture2d.hpp>

#include <array>
#include <cstdint>
#include <map>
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
};

// Reads the models of the objects. Objects whose model can't be read are left out, with a warning.
ObjectsToDraw readObjectModels(const ResourceDatabase &database,
                               std::vector<PlacedObject> objects);

// Draws a playfield's placed objects. Copies of a model that stand near each other are drawn
// together, and disappear together in the distance: the bigger the model, the farther away. Those
// that show from far away are drawn in larger groups there, with a simpler model if the game has one.
class PlayfieldObjects : public godot::Node3D
{
    GDCLASS(PlayfieldObjects, godot::Node3D)

public:
    // Textures has to hold every texture that objects lists. At night the lamps are on.
    void load(const ObjectsToDraw &objects,
              const std::unordered_map<std::uint32_t, godot::Ref<godot::Texture2D>> &textures,
              bool isNight);

protected:
    static void _bind_methods();

private:
    void addLampLights(const ObjectsToDraw &objects);
};

} // namespace neweden

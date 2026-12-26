// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "object_look.h"

#include <godot_cpp/classes/base_material3d.hpp>
#include <godot_cpp/classes/light3d.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/texture2d.hpp>

#include <vector>

namespace neweden {

// Draws a playfield's placed objects. Copies of a model that stand near each other are drawn
// together, and disappear together in the distance: the bigger the model, the farther away. Those
// that show from far away are drawn in larger groups there, with a simpler model if the game has one.
class PlayfieldObjects : public godot::Node3D
{
    GDCLASS(PlayfieldObjects, godot::Node3D)

public:
    // Takes over the lamps. They are off at first, and as bright as they are now when fully on.
    void addLamps(const std::vector<godot::Light3D *> &lamps);

    // The scenery's lamps don't count here. With a snow-free map from createSnowTexture(), snow lies
    // on the objects: each gets a snow cover (see makeSnowCover()), and their solid parts are drawn
    // into the sky-depth map (see SkyDepth).
    void load(const Scenery &scenery, const godot::Ref<godot::Texture2D> &snowFree = {});

    // How bright the lamps are, from 0 to 1.
    void setLamps(float light);

protected:
    static void _bind_methods();

private:
    struct Lamp
    {
        godot::Light3D *light = nullptr;
        float energy = 0; // when it's fully on
    };

    // What glows at night.
    struct Glow
    {
        godot::Ref<godot::BaseMaterial3D> material;
        float strength = 0; // when it's fully on
    };

    void addGlows(const godot::Mesh &mesh);

    std::vector<Lamp> m_lamps;
    std::vector<Glow> m_glows;
    float m_lampLight = 0;
};

} // namespace neweden

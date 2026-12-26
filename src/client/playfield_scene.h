// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "object_look.h"
#include "playfield_ground.h"
#include "playfield_water.h"
#include "water_layout.h"

#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/variant/string.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace neweden {

// The scene of a playfield that people edit. PlayfieldImporter makes it, and never overwrites it.
godot::String playfieldScene(std::uint32_t playfield);

// What that scene shows of the original's playfield. PlayfieldImporter makes it anew each time.
godot::String sceneryScene(std::uint32_t playfield);

// The pictures for RubiKaSky, which PlayfieldImporter also makes. They are Images.
inline constexpr const char *SkyFolder = "res://imported/sky";
inline constexpr const char *SkyStars = "res://imported/sky/stars.res";
inline constexpr const char *SkyMoon = "res://imported/sky/moon.res";

// Whether both are there, so that the playfield can be shown without the game's own files.
bool isImported(std::uint32_t playfield);

// The lakes, rivers and waterfalls that are placed in the playfield's scene, wherever in it they are,
// in the ground's coordinates. Nothing if there's no such scene; also nothing, with a warning, if it
// can't be opened. Where the playfield isn't imported on this computer, Godot reports its scenery as
// missing, but the water is there.
std::optional<WaterLayout> readPlacedWater(std::uint32_t playfield);

// Keeps what the client has to know about the ground on the node that shows it. Liquids are those
// of the game that aren't placed as nodes.
void describeGround(godot::Node &node, const PlayfieldGround &ground,
                    std::span<const WaterTriangle> liquids);

// Keeps on an object's node whether it's drawn before the water, wherever it is moved. The client
// also draws those before it that stand at placed water.
void describePlace(godot::Node &node, BeforeWater beforeWater);

// An imported playfield, as people left it.
struct PlayfieldScene
{
    PlayfieldGround ground;
    godot::Ref<godot::ShaderMaterial> groundMaterial; // null if there's none left
    std::vector<WaterTriangle> liquids; // see describeGround()
    WaterLayout water;
    Scenery scenery;
    // What is drawn as it is: the ground, and what somebody added that isn't a plain mesh. The
    // caller has to delete it.
    godot::Node *rest = nullptr;
};

// Takes the playfield's scene apart. What is hidden in it isn't drawn. Returns nothing and sets error
// if it has no ground that this client can read.
std::optional<PlayfieldScene> openPlayfield(const godot::Ref<godot::PackedScene> &scene,
                                            godot::String &error);

} // namespace neweden

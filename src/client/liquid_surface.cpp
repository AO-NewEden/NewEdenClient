// SPDX-License-Identifier: GPL-3.0-only
#include "liquid_surface.h"

#include "biome.h"
#include "godot_colour.h"
#include "lava_vents.h"
#include "liquid_flow.h"
#include "liquid_shape.h"
#include "toxic_glow.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/omni_light3d.hpp>
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader_material.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <optional>
#include <random>
#include <vector>

namespace neweden {

namespace {

constexpr float HighestBurst = 25; // metres, how far smoke gets from its vent
constexpr float HighestSpray = 25; // metres, how far mist gets from a fall's foot
constexpr std::uint32_t LiquidLayer = 2; // the render layer that only liquids are in

// The original game's colours, except for lava. Alpha is how hard the liquid is to see through.
// Falling liquids have the odd numbers, and look like the still one below them.
std::optional<godot::Color> liquidColour(std::uint32_t type)
{
    switch (type & ~1u) {
    case 4:
        return godot::Color::hex(0x1f3a21f2); // dark green
    case 6:
        return godot::Color::hex(0x27fc05f7); // toxic
    case 8:
        return godot::Color::hex(0x663b1bed); // brown
    case 10:
        return godot::Color::hex(0x33997f99); // blue green
    case 12:
        return godot::Color::hex(0xc8e6ffcc); // pale blue
    case 14:
        return godot::Color::hex(0xffffffff);
    case 16:
        return std::nullopt; // only marks where players leave the playfield
    case 18:
        return godot::Color::hex(0x349dfa33); // clear blue
    default:
        return godot::Color::hex(0x00186acc); // water
    }
}

enum class Water { None, Clean, Oasis, Brown, Scum, Swamp, Toxic }; // as in liquid.gdshader

Water waterKind(std::uint32_t type, Biome biome)
{
    switch (type & ~1u) {
    case 0:
        return biome == Biome::Swamp ? Water::Swamp : Water::Clean;
    case 12:
    case 18:
        return Water::Clean;
    case 10:
        return biome == Biome::Desert ? Water::Scum : Water::Clean;
    case 4:
        return biome == Biome::Desert ? Water::Oasis : Water::Swamp;
    case 8:
        return biome == Biome::Desert ? Water::Brown : Water::None; // elsewhere it's mud
    case StillLiquid::Toxic:
        return Water::Toxic;
    default:
        return Water::None; // mud and the like
    }
}

// How a kind of still water looks in a playfield.
struct LakeLook
{
    godot::Color shallow;
    godot::Color middle;
    godot::Color deep;
    godot::Color deepest;
    float clear; // metres that let about a third of the light through
};

LakeLook lakeLook(Biome biome, Water water)
{
    if (water == Water::Swamp) // almost black from rotten leaves, as in a bayou
        return {{0.06f, 0.055f, 0.03f}, {0.035f, 0.04f, 0.025f}, {0.025f, 0.03f, 0.02f},
                {0.02f, 0.025f, 0.02f}, 0.12f};
    if (water == Water::Oasis) // dark and murky
        return {{0.17f, 0.24f, 0.17f}, {0.11f, 0.24f, 0.21f}, {0.08f, 0.20f, 0.20f},
                {0.06f, 0.16f, 0.18f}, 0.4f};
    if (biome == Biome::Desert && water == Water::Brown) // a shallow one: grey green, clear edge
        return {{0.20f, 0.28f, 0.24f}, {0.08f, 0.14f, 0.13f}, {0.06f, 0.11f, 0.11f},
                {0.05f, 0.09f, 0.09f}, 0.7f};
    if (biome == Biome::Desert && water == Water::Scum) // dark teal, under mats of algae
        return {{0.15f, 0.21f, 0.12f}, {0.05f, 0.18f, 0.15f}, {0.03f, 0.17f, 0.16f},
                {0.02f, 0.14f, 0.14f}, 0.7f};
    if (biome == Biome::Desert) // a big lake: deep teal almost to its shore
        return {{0.07f, 0.32f, 0.29f}, {0.03f, 0.29f, 0.28f}, {0.01f, 0.26f, 0.26f},
                {0.01f, 0.22f, 0.23f}, 0.15f};
    if (biome == Biome::Swamp) // murky, from olive to almost black
        return {{0.27f, 0.27f, 0.13f}, {0.17f, 0.19f, 0.09f}, {0.10f, 0.12f, 0.06f},
                {0.06f, 0.08f, 0.04f}, 0.35f};
    if (biome == Biome::Mountain) // brown from the forest's soil, and almost black where it's deep
        return {{0.20f, 0.185f, 0.125f}, {0.125f, 0.115f, 0.075f}, {0.085f, 0.08f, 0.05f},
                {0.055f, 0.053f, 0.033f}, 0.5f};
    return {{0.085f, 0.085f, 0.05f}, {0.045f, 0.06f, 0.045f}, {0.025f, 0.045f, 0.045f},
            {0.015f, 0.035f, 0.04f}, 3.0f}; // a forest lake: dark, and clear for some metres
}

// A river full of mud: brown, and greenish where it's deep.
const LakeLook MuddyRiver{{0.34f, 0.28f, 0.17f}, {0.29f, 0.25f, 0.15f}, {0.25f, 0.25f, 0.15f},
                          {0.20f, 0.24f, 0.145f}, 0.06f};
const godot::Vector4 MuddyDepths(1.2f, 2.8f, 3.8f, 5.0f); // metres; these rivers are shallow
const godot::Color MuddyFoam(0.80f, 0.72f, 0.60f);

// Water brown from the soil, which lets the eye see a metre or so into it.
const LakeLook BrownWater{{0.25f, 0.19f, 0.11f}, {0.18f, 0.135f, 0.075f}, {0.13f, 0.095f, 0.05f},
                          {0.095f, 0.07f, 0.038f}, 1.0f};
const godot::Color BrownFoam(0.80f, 0.71f, 0.56f);

// How what the water carries tints the mist where it lands: times that of clean water.
godot::Vector3 whiteTint(PlainWater plain)
{
    switch (plain) {
    case PlainWater::Muddy:
        return {0.84f, 0.68f, 0.45f};
    case PlainWater::Brown:
        return {0.88f, 0.74f, 0.53f};
    default:
        return {1, 1, 1};
    }
}

// An oasis lake: olive at the bank, and then as blue as a clear sky.
const LakeLook BlueLake{{0.19f, 0.22f, 0.14f}, {0.14f, 0.25f, 0.30f}, {0.11f, 0.23f, 0.32f},
                        {0.09f, 0.21f, 0.30f}, 0.16f};
const godot::Vector4 BlueDepths(0.1f, 0.7f, 2.5f, 8.0f); // metres; it's blue close to the bank

LakeLook lookOf(Water water, Biome biome, PlainWater plain)
{
    if (water == Water::Clean && plain == PlainWater::Muddy)
        return MuddyRiver;
    if (water == Water::Clean && plain == PlainWater::Brown)
        return BrownWater;
    if (water == Water::Clean && plain == PlainWater::Blue)
        return BlueLake;
    return lakeLook(biome, water);
}

void setLakeLooks(godot::ShaderMaterial &material, Biome biome, PlainWater plain)
{
    const auto lookOf = [&](Water water) { return neweden::lookOf(water, biome, plain); };
    godot::PackedColorArray shallow, middle, deep, deepest;
    godot::PackedFloat32Array clear;
    for (const Water water : {Water::Clean, Water::Oasis, Water::Brown, Water::Scum, Water::Swamp}) {
        const LakeLook look = lookOf(water);
        shallow.push_back(look.shallow);
        middle.push_back(look.middle);
        deep.push_back(look.deep);
        deepest.push_back(look.deepest);
        clear.push_back(look.clear);
    }
    material.set_shader_parameter("lake_shallow", shallow);
    material.set_shader_parameter("lake_middle", middle);
    material.set_shader_parameter("lake_deep", deep);
    material.set_shader_parameter("lake_deepest", deepest);
    material.set_shader_parameter("lake_clear", clear);
    if (biome == Biome::Mountain) { // a light wind breaks up what it mirrors
        material.set_shader_parameter("mirror_ripples", 0.16f);
        material.set_shader_parameter("mirror_wind", 0.24f);
        material.set_shader_parameter("mirror_strength", 0.9f);
    }
    if (biome == Biome::Green) { // small ripples all over it, whether it runs or not
        material.set_shader_parameter("mirror_ripples", 0.1f);
        material.set_shader_parameter("mirror_wind", 0.12f);
        material.set_shader_parameter("own_colour", 0.0f);
        material.set_shader_parameter("least_facing", 0.01f);
    } else { // rivers keep the colour of the lakes
        material.set_shader_parameter("river_colour", lookOf(Water::Clean).middle * 1.3f);
    }
    if (plain == PlainWater::Blue) { // the wind on it doesn't reach the ponds between their palms
        material.set_shader_parameter("lake_depths", BlueDepths);
        material.set_shader_parameter("lake_wind", 0.3f);
        material.set_shader_parameter("own_colour", 0.5f);
    }
    if (plain == PlainWater::Muddy) { // it hides what is in it, but mirrors the banks and a little of the sky
        material.set_shader_parameter("wave_light", 0.3f); // more would look like a bed of gravel
        material.set_shader_parameter("lake_depths", MuddyDepths);
        material.set_shader_parameter("river_colour", godot::Color(0.29f, 0.27f, 0.165f));
        material.set_shader_parameter("foam_colour", MuddyFoam);
        material.set_shader_parameter("murky", 0.9f);
        material.set_shader_parameter("own_colour", 0.4f);
        material.set_shader_parameter("least_facing", 0.01f);
    }
    if (plain == PlainWater::Brown) {
        material.set_shader_parameter("river_colour", BrownWater.middle * 1.3f);
        material.set_shader_parameter("foam_colour", BrownFoam);
        material.set_shader_parameter("murky", 0.75f);
        material.set_shader_parameter("own_colour", 0.4f);
    }
}

godot::Ref<godot::Texture2D> createHeights(const PlayfieldGround &ground)
{
    godot::PackedByteArray bytes;
    bytes.resize(std::int64_t(ground.heights.size() * sizeof(float)));
    std::memcpy(bytes.ptrw(), ground.heights.data(), std::size_t(bytes.size()));
    return godot::ImageTexture::create_from_image(godot::Image::create_from_data(
            std::int32_t(ground.gridWidth), std::int32_t(ground.gridHeight), false,
            godot::Image::FORMAT_RF, bytes));
}

// Triangles that are drawn with the same material.
struct Surface
{
    godot::PackedVector3Array positions;
    godot::PackedVector3Array normals;
    godot::PackedColorArray colours; // only for liquid.gdshader
    godot::PackedVector2Array uvs;
    godot::PackedVector2Array kinds; // UV2
    godot::PackedFloat32Array ways; // CUSTOM0, only for liquid.gdshader, as is CUSTOM1:
    godot::PackedFloat32Array rivers;
    godot::PackedInt32Array indices; // none if every three corners are a triangle
};

// Lava's own surface: UV is the way the nearest fall runs, UV2.x how much it looks like it, and
// UV2.y how much a fall churns it up.
Surface createLava(std::span<const WaterTriangle> water)
{
    const std::vector<LiquidCorner> corners = buildLiquidShape(water, StillLiquid::Lava);
    Surface surface;
    surface.positions.resize(std::int64_t(corners.size()));
    surface.normals.resize(surface.positions.size());
    surface.uvs.resize(surface.positions.size());
    surface.kinds.resize(surface.positions.size());
    godot::Vector3 *position = surface.positions.ptrw(); // adding one by one takes long
    godot::Vector3 *normal = surface.normals.ptrw();
    godot::Vector2 *uv = surface.uvs.ptrw();
    godot::Vector2 *kind = surface.kinds.ptrw();
    for (std::size_t i = 0; i + 2 < corners.size(); i += 3) {
        // Its front faces up. Seen from above that is clockwise, in Godot's coordinates.
        const auto &a = corners[i].place, &b = corners[i + 1].place, &c = corners[i + 2].place;
        const float turn = (b[0] - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (b[2] - a[2]);
        for (const std::size_t k : {i, turn > 0 ? i + 2 : i + 1, turn > 0 ? i + 1 : i + 2}) {
            const LiquidCorner &corner = corners[k];
            *position++ = {corner.place[0], corner.place[1], -corner.place[2]};
            *normal++ = {corner.normal[0], corner.normal[1], -corner.normal[2]};
            *uv++ = {corner.way[0], -corner.way[1]};
            *kind++ = {corner.fall, corner.splash};
        }
    }
    return surface;
}

// Everything else, as liquid.gdshader wants it: the lakes and the rivers, all one mesh.
Surface createWater(const WaterMesh &water, const RiverPicture &rivers, const SeaMap &sea,
                    std::uint32_t playfield)
{
    // Whether sea.gdshader may draw it: at the sea's own level, not a river above it.
    const auto isAtSea = [&sea](const WaterMesh::Vertex &vertex) {
        constexpr float SameLevel = 0.5f; // metres
        if (sea.points.empty() || vertex.type != StillLiquid::Plain)
            return false;
        const auto nearest = [&sea](float place, std::uint32_t count) {
            return std::size_t(std::clamp(std::round(place / sea.cellSize), 0.0f, float(count - 1)));
        };
        const SeaMap::Point &point = sea.points[nearest(vertex.z, sea.height) * sea.width
                                                + nearest(vertex.x, sea.width)];
        return std::abs(point.level - vertex.level) < SameLevel;
    };
    std::map<std::uint32_t, WaterVertexLook> looks;
    for (const WaterMesh::Vertex &vertex : water.vertices) {
        if (!looks.contains(vertex.type))
            looks.emplace(vertex.type, waterVertexLookOf(vertex.type, playfield));
    }
    const auto count = std::int64_t(water.vertices.size());
    Surface surface;
    surface.positions.resize(count);
    surface.normals.resize(count);
    surface.colours.resize(count);
    surface.uvs.resize(count);
    surface.kinds.resize(count);
    surface.ways.resize(count * 4);
    surface.ways.fill(0);
    surface.rivers.resize(count * 4);
    surface.indices.resize(std::int64_t(water.indices.size()));
    godot::Vector3 *position = surface.positions.ptrw();
    godot::Vector3 *normal = surface.normals.ptrw();
    godot::Color *colour = surface.colours.ptrw();
    godot::Vector2 *uv = surface.uvs.ptrw();
    godot::Vector2 *kind = surface.kinds.ptrw();
    float *river = surface.rivers.ptrw();
    for (const WaterMesh::Vertex &vertex : water.vertices) {
        const WaterVertexLook &look = looks.at(vertex.type);
        *position++ = {vertex.x, vertex.level, -vertex.z};
        *normal++ = {0, 1, 0};
        *colour++ = look.colour;
        *uv++ = {isAtSea(vertex) ? 1.f : 0.f, 0};
        *kind++ = look.kind;
        for (const float value : rivers.cornerOf(vertex))
            *river++ = value;
    }
    std::ranges::copy(water.indices, surface.indices.ptrw());
    return surface;
}

// A copy of the material that knows the ground, or null and an error if it's missing.
godot::Ref<godot::ShaderMaterial> loadMaterial(const char *path, const PlayfieldGround &ground,
                                               const godot::Ref<godot::Texture2D> &heights,
                                               std::string &error)
{
    const godot::Ref<godot::ShaderMaterial> original =
            godot::ResourceLoader::get_singleton()->load(path);
    if (original.is_null()) {
        error = std::string("a material is missing: ") + path;
        return {};
    }
    const godot::Ref<godot::ShaderMaterial> material = original->duplicate();
    material->set_shader_parameter("cell_size", ground.cellSize);
    material->set_shader_parameter("ground_heights", heights);
    return material;
}

void addSurface(godot::ArrayMesh &mesh, const Surface &surface,
                const godot::Ref<godot::ShaderMaterial> &material)
{
    godot::Array arrays;
    arrays.resize(godot::Mesh::ARRAY_MAX);
    arrays[godot::Mesh::ARRAY_VERTEX] = surface.positions;
    arrays[godot::Mesh::ARRAY_NORMAL] = surface.normals;
    arrays[godot::Mesh::ARRAY_TEX_UV] = surface.uvs;
    arrays[godot::Mesh::ARRAY_TEX_UV2] = surface.kinds;
    if (!surface.colours.is_empty())
        arrays[godot::Mesh::ARRAY_COLOR] = surface.colours;
    if (!surface.indices.is_empty())
        arrays[godot::Mesh::ARRAY_INDEX] = surface.indices;
    std::uint64_t format = 0;
    if (!surface.ways.is_empty()) {
        arrays[godot::Mesh::ARRAY_CUSTOM0] = surface.ways;
        arrays[godot::Mesh::ARRAY_CUSTOM1] = surface.rivers;
        format = std::uint64_t(godot::Mesh::ARRAY_CUSTOM_RGBA_FLOAT)
                        << godot::Mesh::ARRAY_FORMAT_CUSTOM0_SHIFT
                | std::uint64_t(godot::Mesh::ARRAY_CUSTOM_RGBA_FLOAT)
                        << godot::Mesh::ARRAY_FORMAT_CUSTOM1_SHIFT;
    }
    mesh.add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays, {}, {}, format);
    mesh.surface_set_material(mesh.get_surface_count() - 1, material);
}

// One texel for each cell: the vent's place, its radius and its chance.
godot::Ref<godot::Texture2D> createVentMap(const LavaVents &vents)
{
    godot::PackedFloat32Array texels;
    for (const LavaVents::Vent &vent : vents.vents) {
        for (const float value : {vent.x, -vent.z, vent.radius, vent.chance})
            texels.push_back(value);
    }
    return godot::ImageTexture::create_from_image(godot::Image::create_from_data(
            std::int32_t(vents.width), std::int32_t(vents.height), false,
            godot::Image::FORMAT_RGBAF, texels.to_byte_array()));
}

godot::Ref<godot::Texture2D> createFlowMap(const LiquidFlow &flow)
{
    godot::PackedFloat32Array texels;
    texels.resize(std::int64_t(flow.speeds.size() * 2));
    float *texel = texels.ptrw();
    for (const auto &[x, z] : flow.speeds) {
        *texel++ = x;
        *texel++ = -z;
    }
    return godot::ImageTexture::create_from_image(godot::Image::create_from_data(
            std::int32_t(flow.width), std::int32_t(flow.height), false, godot::Image::FORMAT_RGF,
            texels.to_byte_array()));
}

void showFlow(godot::ShaderMaterial &material, const LiquidFlow &flow)
{
    if (flow.speeds.empty())
        return;
    material.set_shader_parameter("has_flow", true);
    material.set_shader_parameter("flow_map", createFlowMap(flow));
}

// Small quads, each with a transform and four numbers for its shader. Null if there are none.
godot::Ref<godot::MultiMesh> createQuads(const godot::PackedFloat32Array &instances)
{
    if (instances.is_empty())
        return {};
    godot::Ref<godot::QuadMesh> quad;
    quad.instantiate();
    godot::Ref<godot::MultiMesh> quads;
    quads.instantiate();
    quads->set_transform_format(godot::MultiMesh::TRANSFORM_3D);
    quads->set_use_custom_data(true);
    quads->set_mesh(quad);
    quads->set_instance_count(std::int32_t(instances.size() / 16));
    quads->set_buffer(instances);
    return quads;
}

// The mist and the drops where falls run into a pool, more of both for higher falls.
godot::Ref<godot::MultiMesh> createSpray(std::span<const FallFoot> feet)
{
    std::minstd_rand random(1);
    const auto next = [&random] { return float(random() - random.min()) / float(random.max()); };
    godot::PackedFloat32Array instances;
    for (const FallFoot &foot : feet) {
        const float length = std::hypot(foot.to[0] - foot.from[0], foot.to[2] - foot.from[2]);
        const float force = std::clamp(foot.height / 25, 0.05f, 1.5f);
        const auto add = [&](int kind, float step, float depth, float inset) {
            const int count = std::max(int(length / step), 1);
            for (int i = 0; i < count; ++i) {
                const float part = std::lerp(inset, 1 - inset, (float(i) + next()) / float(count));
                const float out = (next() - 0.35f) * depth;
                const float x = std::lerp(foot.from[0], foot.to[0], part) + foot.way[0] * out;
                const float z = std::lerp(foot.from[2], foot.to[2], part) + foot.way[1] * out;
                // Its x axis is the way the fall runs.
                for (const float value : {foot.way[0], 0.f, foot.way[1], x, //
                                          0.f, 1.f, 0.f, foot.from[1], //
                                          -foot.way[1], 0.f, foot.way[0], -z, //
                                          float(kind), next(), force, foot.level})
                    instances.push_back(value);
            }
        };
        const float reach = std::min(force * 2, 1.0f); // near the foot of low ones
        add(0, 0.7f, 6 * reach, 0.12f); // mist
        add(1, 0.07f / std::max(force, 0.3f), 4 * reach, 0.05f); // drops
    }
    return createQuads(instances);
}

// The green light that toxic liquid throws on its shores. Null if there is none.
godot::Node3D *createToxicGlow(const PlayfieldGround &ground, std::span<const WaterTriangle> water)
{
    const auto places = findToxicGlow(ground, water);
    if (places.empty())
        return nullptr;
    auto *lights = memnew(godot::Node3D);
    for (const auto &[x, height, z] : places) {
        auto *light = memnew(godot::OmniLight3D);
        light->set_position({x, height, -z});
        light->set_color(workingColour({0.2f, 1, 0.1f}));
        light->set_param(godot::Light3D::PARAM_ENERGY, 3);
        light->set_param(godot::Light3D::PARAM_RANGE, 24);
        light->set_cull_mask(~LiquidLayer); // the liquid would show each of them as a spot
        light->set_enable_distance_fade(true);
        light->set_distance_fade_begin(200);
        light->set_distance_fade_length(60);
        lights->add_child(light);
    }
    return lights;
}

// Everything the vents can throw up, and what always splashes up where falls run into a pool.
// The shader hides what isn't in the air. Null if there is none of it.
godot::Ref<godot::MultiMesh> createBursts(const LavaVents &vents,
                                          std::span<const WaterTriangle> water)
{
    std::minstd_rand random(1);
    const auto next = [&random] { return float(random() - random.min()) / float(random.max()); };
    godot::PackedFloat32Array instances;
    // The kinds are in lava_burst.gdshader's order, which is also the one they are drawn in: flames
    // show in front of their smoke, and drops in front of both.
    const auto add = [&](std::size_t kind, const std::array<float, 3> &place, float chance,
                         float radius) {
        for (const float value : {1.f, 0.f, 0.f, place[0], //
                                  0.f, 1.f, 0.f, place[1], //
                                  0.f, 0.f, 1.f, -place[2], //
                                  float(kind), next(), chance, radius})
            instances.push_back(value);
    };
    constexpr std::array<int, 3> Counts{14, 4, 44}; // smoke, flames, drops
    for (const LavaVents::Vent &vent : vents.vents) {
        for (std::size_t kind = 0; kind < Counts.size() && vent.radius > 0; ++kind) {
            for (int i = 0; i < Counts[kind]; ++i)
                add(kind, {vent.x, vent.level, vent.z}, vent.chance, vent.radius);
        }
    }
    // Metres between two of each kind. It's a splash, not a fire, so there are no flames.
    constexpr std::array<float, 3> FootSteps{0.45f, 0, 0.16f};
    constexpr float FootInset = 1.5f; // metres
    constexpr float FootDepth = 5; // metres, how wide the strip is that splashes
    constexpr float Always = -1; // instead of a chance
    for (const FallFoot &foot : findFallFeet(water, StillLiquid::Lava)) {
        const auto &from = foot.from, &to = foot.to;
        const float length = std::hypot(to[0] - from[0], to[2] - from[2]);
        if (length <= 0)
            continue;
        const float eastward = (to[0] - from[0]) / length;
        const float northward = (to[2] - from[2]) / length;
        const float inset = std::min(FootInset, length / 3); // the rock is beside it
        for (std::size_t kind = 0; kind < FootSteps.size(); ++kind) {
            const int count = FootSteps[kind] > 0 ? std::max(int(length / FootSteps[kind]), 1) : 0;
            for (int i = 0; i < count; ++i) {
                // Not all in one line, and lower towards the ends.
                const float part = (float(i) + next()) / float(count);
                const float side = kind == 0 ? std::min(inset * 2.5f, length * 0.4f) : inset;
                const float along = std::lerp(side, length - side, part); // smoke spreads
                const float aside = (next() - 0.5f) * FootDepth;
                const float tall = 0.55f + 0.45f * std::sin(part * 3.14159f);
                add(kind, {from[0] + eastward * along - northward * aside, from[1],
                           from[2] + northward * along + eastward * aside}, Always,
                    (1.4f + 1.6f * next()) * tall);
            }
        }
    }
    return createQuads(instances);
}

} // namespace

void LiquidSurface::_bind_methods()
{
}

bool LiquidSurface::showQuads(godot::MultiMeshInstance3D *&node,
                              const godot::Ref<godot::MultiMesh> &quads, const char *material,
                              float reach, std::string &error)
{
    if (quads.is_null())
        return true;
    const godot::Ref<godot::Material> loaded =
            godot::ResourceLoader::get_singleton()->load(material);
    if (loaded.is_null()) {
        error = std::string("a material is missing: ") + material;
        return false;
    }
    if (!node) {
        node = memnew(godot::MultiMeshInstance3D);
        node->set_cast_shadows_setting(SHADOW_CASTING_SETTING_OFF);
        node->set_extra_cull_margin(reach);
        add_child(node);
    }
    node->set_multimesh(quads);
    node->set_material_override(loaded);
    return true;
}

bool LiquidSurface::load(const WaterMesh &lakesAndRivers, const RiverPicture &rivers,
                         std::span<const FallFoot> feet, std::span<const WaterTriangle> original,
                         const PlayfieldGround &ground, std::uint32_t playfield, const SeaMap &sea,
                         const godot::Ref<godot::Texture2D> &seaMap, bool frozen,
                         std::string &error)
{
    set_mesh({});
    m_waterMaterial = {};
    for (godot::MultiMeshInstance3D *quads : {m_bursts, m_spray}) {
        if (quads)
            quads->set_multimesh({});
    }
    set_layer_mask(LiquidLayer);
    if (m_toxicGlow)
        m_toxicGlow->queue_free();
    m_toxicGlow = createToxicGlow(ground, original);
    if (m_toxicGlow)
        add_child(m_toxicGlow);

    const std::vector<WaterTriangle> water = markSteepWater(original);
    const Surface lava = createLava(water);
    const Surface others = createWater(lakesAndRivers, rivers, sea, playfield);
    // Falls too: they are drawn with the same material.
    const bool hasWater = std::ranges::any_of(water, [](const WaterTriangle &triangle) {
        const std::uint32_t still = triangle.type & ~1u;
        return still != StillLiquid::Lava && still != StillLiquid::ExitMarker;
    });
    if (lava.positions.is_empty() && !hasWater)
        return true;

    godot::Ref<godot::ArrayMesh> mesh;
    mesh.instantiate();
    const godot::Ref<godot::Texture2D> heights = createHeights(ground);
    if (hasWater) {
        const auto material = loadMaterial("res://liquid.tres", ground, heights, error);
        if (material.is_null())
            return false;
        material->set_shader_parameter("has_sea", seaMap.is_valid());
        material->set_shader_parameter("sea_map", seaMap);
        material->set_shader_parameter("frozen", frozen);
        setLakeLooks(**material, biomeOf(playfield), plainWaterOf(playfield));
        material->set_shader_parameter("has_rivers", rivers.texture.is_valid());
        material->set_shader_parameter("river_picture", rivers.texture);
        material->set_shader_parameter("river_cell", rivers.cellSize);
        material->set_shader_parameter("has_standing", rivers.standing.is_valid());
        material->set_shader_parameter("river_standing", rivers.standing);
        if (!others.positions.is_empty())
            addSurface(**mesh, others, material);
        m_waterMaterial = material;
        if (!showQuads(m_spray, createSpray(feet), "res://fall_spray.tres", HighestSpray, error))
            return false;
        // The last playfield's tint would stay on it: the material is loaded only once.
        const godot::Ref<godot::ShaderMaterial> spray =
                m_spray ? m_spray->get_material_override() : godot::Ref<godot::Material>();
        if (spray.is_valid())
            spray->set_shader_parameter("white_tint", whiteTint(plainWaterOf(playfield)));
    }
    if (!lava.positions.is_empty()) {
        const auto material = loadMaterial("res://lava.tres", ground, heights, error);
        if (material.is_null())
            return false;
        showFlow(**material, findLavaFlow(ground, water));
        const LavaVents vents = findLavaVents(ground, water);
        if (!vents.vents.empty()) {
            material->set_shader_parameter("has_vents", true);
            material->set_shader_parameter("vent_map", createVentMap(vents));
            material->set_shader_parameter("vent_cell", LavaVents::Cell);
        }
        if (!showQuads(m_bursts, createBursts(vents, water), "res://lava_burst.tres", HighestBurst,
                       error))
            return false;
        addSurface(**mesh, lava, material);
    }
    set_mesh(mesh);
    return true;
}

std::array<float, 4> RiverPicture::cornerOf(const WaterMesh::Vertex &vertex) const
{
    if (vertex.grid < 0 || std::size_t(vertex.grid) >= places.size())
        return {0, 0, 0, vertex.level};
    const auto &[x, z, column, row, coarser] = places[std::size_t(vertex.grid)];
    const float cell = std::ldexp(cellSize, coarser);
    // How much counts, from 0 to 1, on top of twice how often the cells are doubled.
    return {float(column) + (vertex.x - x) / cell, float(row) + (vertex.z - z) / cell,
            float(2 * coarser) + vertex.shown, vertex.level};
}

WaterLook waterLookOf(std::uint32_t still, std::uint32_t playfield)
{
    const Biome biome = biomeOf(playfield);
    const LakeLook look = lookOf(waterKind(still, biome), biome, plainWaterOf(playfield));
    return {look.middle, look.clear};
}

WaterVertexLook waterVertexLookOf(std::uint32_t still, std::uint32_t playfield)
{
    const Biome biome = biomeOf(playfield);
    const std::uint32_t type = still & ~1u;
    return {liquidColour(type).value_or(godot::Color(1, 1, 1)),
            godot::Vector2(float(waterKind(type, biome)), mirrorsLand(biome, type) ? 2 : 1)};
}

} // namespace neweden

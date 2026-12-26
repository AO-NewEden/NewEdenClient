// SPDX-License-Identifier: GPL-3.0-only
#include "playfield_scene.h"

#include "water_nodes.h"

#include <godot_cpp/classes/curve3d.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <array>
#include <cmath>

namespace neweden {

namespace {

// The game's z runs the other way from Godot's.
std::array<float, 3> fromGodot(godot::Vector3 v)
{
    return {float(v.x), float(v.y), float(-v.z)};
}

void addLake(const Lake &lake, const godot::Transform3D &place, WaterLayout &layout)
{
    LaidLake laid;
    laid.kind = std::uint32_t(lake.kind());
    laid.level = float(place.origin.y);
    laid.standsStill = lake.standsStill();
    for (const godot::Vector2 corner : lake.outline()) {
        const std::array<float, 3> at = fromGodot(place.xform(godot::Vector3(corner.x, 0, corner.y)));
        laid.outline.push_back({at[0], at[2]});
    }
    if (laid.outline.size() >= 3)
        layout.lakes.push_back(std::move(laid));
}

void addRiver(const River &river, const godot::Transform3D &place, WaterLayout &layout)
{
    LaidRiver laid;
    laid.kind = std::uint32_t(river.kind());
    laid.flow = river.flow();
    laid.runsOut = river.runsOut();
    const godot::Ref<godot::Curve3D> curve = river.get_curve();
    const godot::PackedFloat32Array widths = river.widths();
    for (int i = 0; curve.is_valid() && i < curve->get_point_count(); ++i) {
        LaidRiver::Point point;
        point.place = fromGodot(place.xform(curve->get_point_position(i)));
        point.before = fromGodot(place.basis.xform(curve->get_point_in(i)));
        point.after = fromGodot(place.basis.xform(curve->get_point_out(i)));
        point.width = i < widths.size() ? widths[i] : River::DefaultWidth;
        laid.points.push_back(point);
    }
    if (laid.points.size() >= 2)
        layout.rivers.push_back(std::move(laid));
}

void addWaterfall(const Waterfall &fall, const godot::Transform3D &place, WaterLayout &layout)
{
    const std::array<float, 3> way = fromGodot(-place.basis.get_column(2));
    const float length = std::hypot(way[0], way[2]);
    if (length <= 0)
        return; // it looks straight up or down
    LaidFall laid;
    laid.kind = std::uint32_t(fall.kind());
    laid.lip = fromGodot(place.origin);
    laid.way = {way[0] / length, way[2] / length};
    laid.width = fall.width();
    laid.drop = fall.drop();
    laid.reach = fall.reach();
    laid.flow = fall.flow();
    layout.falls.push_back(laid);
}

// The nodes aren't in the tree, so they don't know their places in the world.
void addWaters(const godot::Node &node, const godot::Transform3D &parent, WaterLayout &layout)
{
    const auto *placed = godot::Object::cast_to<godot::Node3D>(&node);
    const godot::Transform3D place = placed ? parent * placed->get_transform() : parent;
    if (const auto *lake = godot::Object::cast_to<Lake>(&node))
        addLake(*lake, place, layout);
    else if (const auto *river = godot::Object::cast_to<River>(&node))
        addRiver(*river, place, layout);
    else if (const auto *fall = godot::Object::cast_to<Waterfall>(&node))
        addWaterfall(*fall, place, layout);
    for (int i = 0; i < node.get_child_count(); ++i)
        addWaters(*node.get_child(i), place, layout);
}

} // namespace

godot::String playfieldScene(std::uint32_t playfield)
{
    return godot::vformat("res://playfields/%d.tscn", playfield);
}

std::optional<WaterLayout> readPlacedWater(std::uint32_t playfield)
{
    auto *loader = godot::ResourceLoader::get_singleton();
    const godot::String path = playfieldScene(playfield);
    if (!loader->exists(path))
        return std::nullopt;
    const godot::Ref<godot::PackedScene> scene = loader->load(path);
    godot::Node *root = scene.is_valid() ? scene->instantiate() : nullptr;
    if (!root) {
        godot::UtilityFunctions::push_warning(godot::vformat(
                "%s can't be opened, so its water isn't used", path));
        return std::nullopt;
    }
    WaterLayout layout;
    addWaters(*root, godot::Transform3D(), layout);
    memdelete(root);
    return layout;
}

} // namespace neweden

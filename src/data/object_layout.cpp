// SPDX-License-Identifier: GPL-3.0-only
#include "object_layout.h"

#include "model.h"
#include "sea_map.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <tuple>
#include <utility>

namespace neweden {

namespace {

using Vector = std::array<float, 3>;

constexpr float Infinity = std::numeric_limits<float>::infinity();

Vector scaled(const Vector &vector, float factor)
{
    return {vector[0] * factor, vector[1] * factor, vector[2] * factor};
}

// The columns of the quaternion's rotation matrix: where it turns the x, y and z axes.
std::array<Vector, 3> turnedAxes(std::array<float, 4> q)
{
    const float length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (length == 0)
        return {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    for (float &value : q)
        value /= length;
    const auto [x, y, z, w] = q;
    return {{
            {1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)},
            {2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)},
            {2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)},
    }};
}

// The box around a model, and how much there is to draw in it.
struct Extent
{
    Vector low{Infinity, Infinity, Infinity};
    Vector high{-Infinity, -Infinity, -Infinity};
    std::size_t triangles = 0;
};

Extent extentOf(const Model &model)
{
    Extent result;
    for (const Model::Part &part : model.parts) {
        result.triangles += part.corners.size() / 3;
        for (const Model::Vertex &vertex : part.vertices) {
            for (std::size_t axis = 0; axis < 3; ++axis) {
                result.low[axis] = std::min(result.low[axis], vertex.position[axis]);
                result.high[axis] = std::max(result.high[axis], vertex.position[axis]);
            }
        }
    }
    return result;
}

} // namespace

std::array<float, 3> Placement::apply(const std::array<float, 3> &point) const
{
    Vector result = origin;
    for (std::size_t axis = 0; axis < 3; ++axis) {
        for (std::size_t i = 0; i < 3; ++i)
            result[i] += axes[axis][i] * point[axis];
    }
    return result;
}

Placement placementOf(const PlacedObject &object)
{
    const std::array<Vector, 3> turned = turnedAxes(object.rotation);
    // The model's x axis is stretched, and rises by the shear for each stretched unit.
    const float rise = object.shear * object.stretch;
    Vector x;
    for (std::size_t i = 0; i < 3; ++i)
        x[i] = turned[0][i] * object.stretch + turned[1][i] * rise;

    Placement placement;
    placement.axes = {scaled(x, object.scale), scaled(turned[1], object.scale),
                      scaled(turned[2], object.scale)};
    placement.origin = object.position;
    return placement;
}

float largestScale(const Placement &placement)
{
    const auto &[x, y, z] = placement.axes;
    const float height = std::hypot(y[0], y[1], y[2]);
    // A sheared model's x axis also rises, which makes it no larger.
    float rise = 0;
    for (std::size_t i = 0; i < 3 && height > 0; ++i)
        rise += x[i] * y[i] / height;
    const float length = std::hypot(x[0], x[1], x[2]);
    const float width = std::sqrt(std::max(length * length - rise * rise, 0.0f));
    return std::max({width, height, std::hypot(z[0], z[1], z[2])});
}

std::int32_t largeSquare(std::int32_t small, std::int32_t count)
{
    return (small >= 0 ? small : small - count + 1) / count; // rounds down, also below zero
}

bool canStandIn(const Model &low, const Model &full)
{
    constexpr float MostOff = 0.2f; // of the full model's radius
    const Extent small = extentOf(low);
    const Extent large = extentOf(full);
    if (small.triangles == 0 || small.triangles >= large.triangles)
        return false;
    const float radius = std::hypot(large.high[0] - large.low[0], large.high[1] - large.low[1],
                                    large.high[2] - large.low[2])
            / 2;
    for (std::size_t axis = 0; axis < 3; ++axis) {
        if (std::abs(small.low[axis] - large.low[axis]) > radius * MostOff
            || std::abs(small.high[axis] - large.high[axis]) > radius * MostOff)
            return false;
    }
    return true;
}

std::vector<BeforeWater> findObjectsAtWater(std::span<const PlacedModel> objects,
                                            std::span<const WaterTriangle> water, Biome biome,
                                            const SeaMap &sea)
{
    constexpr float LeastDepth = 0.5f; // metres
    constexpr float MirrorReach = 60; // metres; what is farther away hardly shows in the water
    // Water can come in thousands of small triangles. Most are ruled out by the box around them.
    struct Box
    {
        float lowX, highX, lowZ, highZ;
    };
    std::vector<Box> boxes;
    boxes.reserve(water.size());
    for (const WaterTriangle &triangle : water) {
        const auto &[a, b, c] = triangle.corners;
        boxes.push_back({std::min({a[0], b[0], c[0]}) - MirrorReach, std::max({a[0], b[0], c[0]}) + MirrorReach,
                         std::min({a[2], b[2], c[2]}) - MirrorReach, std::max({a[2], b[2], c[2]}) + MirrorReach});
    }
    std::vector<BeforeWater> result(objects.size(), BeforeWater::No);
    std::vector<WaterTriangle> nearby;
    for (std::size_t i = 0; i < objects.size(); ++i) {
        const auto &[model, placement] = objects[i];
        if (!model)
            continue;
        const auto &[x, height, z] = placement.origin;
        const bool byTheSea = sea.isNear(x, z, MirrorReach);
        nearby.clear();
        std::size_t next = 0;
        for (const Box &box : boxes) {
            if (x >= box.lowX && x <= box.highX && z >= box.lowZ && z <= box.highZ)
                nearby.push_back(water[next]);
            ++next;
        }
        for (const WaterTriangle &triangle : nearby) {
            const bool plain = triangle.type == StillLiquid::Plain;
            if ((plain && byTheSea) || !mirrorsLand(biome, triangle.type)
                || distanceTo(triangle, x, z) >= MirrorReach)
                continue;
            // The trees around these have leaves too soft to only cut them out.
            if (plain || triangle.type == StillLiquid::BlueGreen) {
                result[i] = BeforeWater::Also;
                continue;
            }
            result[i] = BeforeWater::Only;
            break;
        }
        const auto level = stillLevelAt(nearby, x, z);
        if (!level)
            continue;
        const auto isUnder = [&place = objects[i].placement, &level](const Model::Vertex &vertex) {
            return place.apply(vertex.position)[1] < *level - LeastDepth;
        };
        if (std::ranges::any_of(model->parts, [&](const Model::Part &part) {
                return std::ranges::any_of(part.vertices, isUnder);
            }))
            result[i] = BeforeWater::Only;
    }
    return result;
}

std::vector<ObjectGroup> groupObjects(std::span<const LaidObject> objects, float side)
{
    using Key = std::tuple<std::size_t, std::int32_t, std::int32_t, BeforeWater>;
    std::map<Key, std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < objects.size(); ++i) {
        const LaidObject &object = objects[i];
        const auto column = std::int32_t(std::floor(object.placement.origin[0] / side));
        const auto row = std::int32_t(std::floor(object.placement.origin[2] / side));
        groups[Key(object.look, column, row, object.beforeWater)].push_back(i);
    }

    std::vector<ObjectGroup> result;
    result.reserve(groups.size());
    for (auto &[key, members] : groups) {
        const auto [look, column, row, beforeWater] = key;
        result.push_back({look, beforeWater, column, row, std::move(members)});
    }
    return result;
}

} // namespace neweden

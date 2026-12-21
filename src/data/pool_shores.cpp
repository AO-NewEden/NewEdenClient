// SPDX-License-Identifier: GPL-3.0-only
#include "pool_shores.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>

namespace neweden {

namespace {

constexpr std::uint32_t ExitMarker = 16; // a liquid type: see liquidColour()
constexpr float Flat = 0.01f; // metres between the corners of a triangle that lies still
constexpr float Tiny = 1e-4f; // square metres; smaller pieces are left out

using Point = std::array<float, 2>; // x and z
using Polygon = std::vector<Point>;

float cross(Point a, Point b, Point c)
{
    return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
}

float areaOf(const Polygon &polygon)
{
    float twice = 0;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const Point &a = polygon[i];
        const Point &b = polygon[(i + 1) % polygon.size()];
        twice += a[0] * b[1] - b[0] * a[1];
    }
    return std::abs(twice) / 2;
}

// The part of a convex polygon on the left of the line from a to b, or on its right.
Polygon clip(const Polygon &polygon, Point a, Point b, bool left)
{
    Polygon result;
    const auto side = [&](Point p) { return left ? cross(a, b, p) : -cross(a, b, p); };
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const Point &from = polygon[i];
        const Point &to = polygon[(i + 1) % polygon.size()];
        const float sideFrom = side(from);
        const float sideTo = side(to);
        if (sideFrom >= 0)
            result.push_back(from);
        if ((sideFrom >= 0) != (sideTo >= 0)) {
            const float t = sideFrom / (sideFrom - sideTo);
            result.push_back({from[0] + (to[0] - from[0]) * t, from[1] + (to[1] - from[1]) * t});
        }
    }
    return result;
}

// What is left of a convex polygon outside a triangle, as convex pieces that don't overlap.
std::vector<Polygon> subtract(const Polygon &polygon, std::array<Point, 3> triangle)
{
    if (cross(triangle[0], triangle[1], triangle[2]) < 0)
        std::swap(triangle[1], triangle[2]); // anticlockwise, so that inside is on the left
    std::vector<Polygon> pieces;
    Polygon rest = polygon;
    for (std::size_t i = 0; i < 3 && rest.size() >= 3; ++i) {
        const Point &a = triangle[i];
        const Point &b = triangle[(i + 1) % 3];
        Polygon outside = clip(rest, a, b, false);
        if (outside.size() >= 3 && areaOf(outside) > Tiny)
            pieces.push_back(std::move(outside));
        rest = clip(rest, a, b, true);
    }
    return pieces;
}

} // namespace

std::vector<WaterTriangle> fillPoolShores(const PlayfieldGround &ground,
                                          std::span<const WaterTriangle> water, const SeaMap &sea)
{
    const std::uint32_t across = ground.cellsAcross;
    const std::uint32_t down = ground.cellsDown;
    if (across == 0 || down == 0)
        return {};
    const float size = ground.cellSize;
    const auto lowest = [&](std::uint32_t column, std::uint32_t row) {
        const auto height = [&](std::uint32_t c, std::uint32_t r) {
            return ground.heights[std::size_t(r) * ground.gridWidth + c];
        };
        return std::min({height(column, row), height(column + 1, row), height(column, row + 1),
                         height(column + 1, row + 1)});
    };
    const auto isSea = [&sea](float x, float z) {
        if (sea.points.empty())
            return false;
        const auto nearest = [&sea](float place, std::uint32_t count) {
            return std::size_t(std::clamp(std::round(place / sea.cellSize), 0.0f,
                                          float(count - 1)));
        };
        return sea.points[nearest(z, sea.height) * sea.width + nearest(x, sea.width)].distance
                != SeaMap::NoSea;
    };

    // The level and kind of the pool that fills each cell, and how far that is from the pool.
    struct Fill
    {
        float level = std::numeric_limits<float>::quiet_NaN();
        std::uint32_t type = 0;
        float distance = 0;
    };
    std::vector<Fill> fills(std::size_t(across) * down);
    std::deque<std::array<std::uint32_t, 2>> waiting;
    for (const WaterTriangle &triangle : water) {
        const auto &[a, b, c] = triangle.corners;
        if ((triangle.type & 1u) || triangle.type == ExitMarker
            || triangle.type == StillLiquid::Lava
            || std::max({a[1], b[1], c[1]}) - std::min({a[1], b[1], c[1]}) > Flat
            || isSea((a[0] + b[0] + c[0]) / 3, (a[2] + b[2] + c[2]) / 3))
            continue;
        const float level = (a[1] + b[1] + c[1]) / 3;
        const auto first = [size](float place) {
            return std::uint32_t(std::max(0.0f, std::floor(place / size)));
        };
        const auto last = [size](float place, std::uint32_t count) {
            return std::min(count - 1, std::uint32_t(std::max(0.0f, std::floor(place / size))));
        };
        for (std::uint32_t row = first(std::min({a[2], b[2], c[2]}));
             row <= last(std::max({a[2], b[2], c[2]}), down); ++row) {
            for (std::uint32_t column = first(std::min({a[0], b[0], c[0]}));
                 column <= last(std::max({a[0], b[0], c[0]}), across); ++column) {
                Fill &fill = fills[std::size_t(row) * across + column];
                if (!std::isnan(fill.level) || lowest(column, row) >= level)
                    continue;
                // Only cells that the triangle covers some of.
                const float west = float(column) * size;
                const float south = float(row) * size;
                float outside = 0;
                for (const Polygon &piece :
                     subtract({{west, south}, {west + size, south}, {west + size, south + size},
                               {west, south + size}},
                              {{{a[0], a[2]}, {b[0], b[2]}, {c[0], c[2]}}}))
                    outside += areaOf(piece);
                if (outside >= size * size - Tiny)
                    continue;
                fill = {level, triangle.type, 0};
                waiting.push_back({column, row});
            }
        }
    }

    // Spread over the ground below each pool's level, nearest first.
    while (!waiting.empty()) {
        const auto [column, row] = waiting.front();
        waiting.pop_front();
        const Fill from = fills[std::size_t(row) * across + column];
        const std::array<std::array<int, 2>, 4> steps{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};
        for (const auto &[dc, dr] : steps) {
            const std::int64_t c = std::int64_t(column) + dc;
            const std::int64_t r = std::int64_t(row) + dr;
            if (c < 0 || r < 0 || c >= across || r >= down)
                continue;
            Fill &fill = fills[std::size_t(r) * across + std::size_t(c)];
            if (!std::isnan(fill.level) || from.distance + size > ShoreReach
                || lowest(std::uint32_t(c), std::uint32_t(r)) >= from.level)
                continue;
            fill = {from.level, from.type, from.distance + size};
            waiting.push_back({std::uint32_t(c), std::uint32_t(r)});
        }
    }

    // Each filled cell, less the water already there.
    std::vector<WaterTriangle> added;
    for (std::uint32_t row = 0; row < down; ++row) {
        for (std::uint32_t column = 0; column < across; ++column) {
            const Fill &fill = fills[std::size_t(row) * across + column];
            if (std::isnan(fill.level))
                continue;
            const float west = float(column) * size;
            const float south = float(row) * size;
            std::vector<Polygon> pieces{
                    {{west, south}, {west + size, south}, {west + size, south + size},
                     {west, south + size}}};
            for (const WaterTriangle &triangle : water) {
                const auto &[a, b, c] = triangle.corners;
                if (triangle.type == ExitMarker || std::max({a[0], b[0], c[0]}) <= west
                    || std::min({a[0], b[0], c[0]}) >= west + size
                    || std::max({a[2], b[2], c[2]}) <= south
                    || std::min({a[2], b[2], c[2]}) >= south + size)
                    continue;
                std::vector<Polygon> left;
                for (const Polygon &piece : pieces) {
                    for (Polygon &rest :
                         subtract(piece, {{{a[0], a[2]}, {b[0], b[2]}, {c[0], c[2]}}}))
                        left.push_back(std::move(rest));
                }
                pieces = std::move(left);
            }
            for (const Polygon &piece : pieces) {
                for (std::size_t i = 1; i + 1 < piece.size(); ++i) {
                    const auto corner = [&fill](Point p) {
                        return std::array<float, 3>{p[0], fill.level, p[1]};
                    };
                    added.push_back({fill.type,
                                     {corner(piece[0]), corner(piece[i]), corner(piece[i + 1])}});
                }
            }
        }
    }
    return added;
}

} // namespace neweden

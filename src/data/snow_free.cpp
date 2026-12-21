// SPDX-License-Identifier: GPL-3.0-only
#include "snow_free.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace neweden {

namespace {

constexpr std::uint32_t ExitMarker = 16; // a liquid type: see liquidColour()
constexpr float Far = 1e30f; // a squared distance from no liquid at all

// The height of a triangle's surface above a place, or its top for a fall that hangs straight down.
float surfaceHeight(const WaterTriangle &triangle, float x, float z)
{
    const auto &[a, b, c] = triangle.corners;
    const std::array<float, 3> normal = upwardNormal(triangle);
    const float across = std::hypot(normal[0], normal[1], normal[2]);
    if (normal[1] <= 0.01f * across)
        return std::max({a[1], b[1], c[1]});
    return a[1] - (normal[0] * (x - a[0]) + normal[2] * (z - a[2])) / normal[1];
}

// Squared distances along one row or column, in points, to the nearest point whose value is 0
// (Felzenszwalb and Huttenlocher's distance transform).
void transform(std::span<float> values, std::vector<std::size_t> &parabolas,
               std::vector<double> &bounds, std::vector<float> &result)
{
    const std::size_t count = values.size();
    if (std::ranges::all_of(values, [](float value) { return value >= Far; }))
        return;
    parabolas.resize(count);
    bounds.resize(count + 1);
    result.resize(count);
    const auto meeting = [&values](std::size_t q, std::size_t p) {
        const double dq = double(q);
        const double dp = double(p);
        return ((double(values[q]) + dq * dq) - (double(values[p]) + dp * dp)) / (2 * (dq - dp));
    };
    std::size_t last = 0;
    parabolas[0] = 0;
    bounds[0] = -std::numeric_limits<double>::infinity();
    bounds[1] = std::numeric_limits<double>::infinity();
    for (std::size_t q = 1; q < count; ++q) {
        if (values[q] >= Far)
            continue;
        if (values[parabolas[0]] >= Far) { // the first liquid in the line
            parabolas[0] = q;
            continue;
        }
        double meet = meeting(q, parabolas[last]);
        while (meet <= bounds[last]) { // never past the first: bounds[0] is minus infinity
            --last;
            meet = meeting(q, parabolas[last]);
        }
        ++last;
        parabolas[last] = q;
        bounds[last] = meet;
        bounds[last + 1] = std::numeric_limits<double>::infinity();
    }
    std::size_t k = 0;
    for (std::size_t q = 0; q < count; ++q) {
        while (bounds[k + 1] < double(q))
            ++k;
        const double away = double(q) - double(parabolas[k]);
        result[q] = float(away * away + double(values[parabolas[k]]));
    }
    std::ranges::copy(result, values.begin());
}

} // namespace

float SnowFreeMap::snowAt(float x, float z) const
{
    if (snow.empty())
        return 1;
    const float column = std::clamp(x / CellSize, 0.0f, float(width - 1));
    const float row = std::clamp(z / CellSize, 0.0f, float(height - 1));
    const auto west = std::min(std::uint32_t(column), width - std::min(width, 2u));
    const auto south = std::min(std::uint32_t(row), height - std::min(height, 2u));
    const auto east = std::min(west + 1, width - 1);
    const auto north = std::min(south + 1, height - 1);
    const float alongX = column - float(west);
    const float alongZ = row - float(south);
    const auto at = [this](std::uint32_t c, std::uint32_t r) {
        return float(snow[std::size_t(r) * width + c]) / 255;
    };
    const float southSide = at(west, south) + (at(east, south) - at(west, south)) * alongX;
    const float northSide = at(west, north) + (at(east, north) - at(west, north)) * alongX;
    return southSide + (northSide - southSide) * alongZ;
}

SnowFreeMap findSnowFree(const PlayfieldGround &ground, std::span<const WaterTriangle> water,
                         const SeaMap &sea)
{
    SnowFreeMap map;
    map.width = std::uint32_t(float(ground.cellsAcross) * ground.cellSize / SnowFreeMap::CellSize)
            + 1;
    map.height = std::uint32_t(float(ground.cellsDown) * ground.cellSize / SnowFreeMap::CellSize)
            + 1;
    if (ground.cellsAcross == 0 || ground.cellsDown == 0)
        return {};

    // Points close enough to a liquid's edge to stand for it, so that no edge between them is
    // missed.
    const float half = std::numbers::sqrt2_v<float> / 2 * SnowFreeMap::CellSize;
    std::vector<float> distances(std::size_t(map.width) * map.height, Far); // from lava and acid
    std::vector<float> wet(distances.size(), Far); // 0 under the other liquids
    const auto mark = [&](std::vector<float> &marked, float west, float east, float south,
                          float north, auto &&isLiquid) {
        const auto first = [](float place) {
            return std::uint32_t(std::max(0.0f, std::ceil(place / SnowFreeMap::CellSize)));
        };
        const auto last = [](float place, std::uint32_t count) {
            return std::min(count - 1,
                            std::uint32_t(std::max(0.0f, std::floor(place / SnowFreeMap::CellSize))));
        };
        if (east < 0 || north < 0)
            return;
        for (std::uint32_t row = first(south); row <= last(north, map.height); ++row) {
            for (std::uint32_t column = first(west); column <= last(east, map.width); ++column) {
                float &distance = marked[std::size_t(row) * map.width + column];
                if (distance > 0
                    && isLiquid(float(column) * SnowFreeMap::CellSize,
                                float(row) * SnowFreeMap::CellSize))
                    distance = 0;
            }
        }
    };

    for (const WaterTriangle &triangle : water) {
        const std::uint32_t still = triangle.type & ~1u;
        if (still == ExitMarker)
            continue;
        // Snow keeps its distance from lava and acid, but lies right up to the other liquids.
        const bool keepsAway = still == StillLiquid::Lava || still == StillLiquid::Toxic;
        const float edge = keepsAway ? half : 0;
        const auto &[a, b, c] = triangle.corners;
        // Through shallow water the ground shows, so snow lies under it, up to the edge as seen.
        const float under = keepsAway ? 0 : SnowFreeMap::SnowUnderWater;
        mark(keepsAway ? distances : wet, std::min({a[0], b[0], c[0]}) - edge,
             std::max({a[0], b[0], c[0]}) + edge, std::min({a[2], b[2], c[2]}) - edge,
             std::max({a[2], b[2], c[2]}) + edge, [&](float x, float z) {
                 return distanceTo(triangle, x, z) <= edge
                         && surfaceHeight(triangle, x, z) > groundHeightAt(ground, x, z) + under;
             });
    }

    const std::vector<std::uint8_t> lava = findCooledLava(ground);
    for (std::uint32_t row = 0; row < ground.cellsDown && !lava.empty(); ++row) {
        for (std::uint32_t column = 0; column < ground.cellsAcross; ++column) {
            if (lava[std::size_t(row) * (ground.gridWidth - 1) + column] == 0)
                continue;
            const float west = float(column) * ground.cellSize;
            const float south = float(row) * ground.cellSize;
            mark(distances, west - half, west + ground.cellSize + half, south - half,
                 south + ground.cellSize + half, [](float, float) { return true; });
        }
    }

    std::vector<std::size_t> parabolas;
    std::vector<double> bounds;
    std::vector<float> result;
    std::vector<float> line(map.height);
    for (std::uint32_t column = 0; column < map.width; ++column) {
        for (std::uint32_t row = 0; row < map.height; ++row)
            line[row] = distances[std::size_t(row) * map.width + column];
        transform(line, parabolas, bounds, result);
        for (std::uint32_t row = 0; row < map.height; ++row)
            distances[std::size_t(row) * map.width + column] = line[row];
    }
    for (std::uint32_t row = 0; row < map.height; ++row)
        transform(std::span(distances).subspan(std::size_t(row) * map.width, map.width), parabolas,
                  bounds, result);

    const auto runsUp = [&](float x, float z) {
        if (sea.points.empty())
            return false;
        const auto nearest = [&sea](float place, std::uint32_t count) {
            return std::size_t(std::clamp(std::round(place / sea.cellSize), 0.0f,
                                          float(count - 1)));
        };
        const SeaMap::Point &point = sea.points[nearest(z, sea.height) * sea.width
                                                + nearest(x, sea.width)];
        return point.distance < 0 && point.distance > -SnowFreeMap::RunUpReach
                && groundHeightAt(ground, x, z) < point.level + SeaMap::MostRunUp;
    };

    map.snow.resize(distances.size());
    for (std::uint32_t row = 0; row < map.height; ++row) {
        for (std::uint32_t column = 0; column < map.width; ++column) {
            const std::size_t i = std::size_t(row) * map.width + column;
            const float x = float(column) * SnowFreeMap::CellSize;
            const float z = float(row) * SnowFreeMap::CellSize;
            const float distance = distances[i] >= Far
                    ? std::numeric_limits<float>::infinity()
                    : std::sqrt(distances[i]) * SnowFreeMap::CellSize;
            const float share = std::clamp(
                    (distance - SnowFreeMap::Reach - SnowFreeMap::Margin) / SnowFreeMap::Fade,
                    0.0f, 1.0f);
            map.snow[i] = wet[i] == 0 || runsUp(x, z) ? 0
                                                        : std::uint8_t(std::lround(share * 255));
        }
    }
    return map;
}

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#include "water_bodies.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <map>
#include <numeric>
#include <tuple>

namespace neweden {

namespace {

constexpr int Downhill = 2000; // steps, at most, that a spill is followed down the ground
constexpr float Below = 0.5f; // metres lower that a body must lie to be what a spill runs into

// Joins sets of indices; find() gives each set's one representative.
class Sets
{
public:
    explicit Sets(std::size_t count) : m_parent(count) { std::iota(m_parent.begin(), m_parent.end(), 0); }

    std::size_t find(std::size_t i)
    {
        while (m_parent[i] != i)
            i = m_parent[i] = m_parent[m_parent[i]];
        return i;
    }

    void join(std::size_t a, std::size_t b) { m_parent[find(a)] = find(b); }

private:
    std::vector<std::size_t> m_parent;
};

bool isStill(const WaterTriangle &triangle)
{
    return (triangle.type & 1u) == 0 && triangle.type != StillLiquid::Lava
            && triangle.type != StillLiquid::ExitMarker;
}

// Whether a place across the map lies on a triangle, edges included.
bool covers(const WaterTriangle &triangle, float x, float z)
{
    const auto &[a, b, c] = triangle.corners;
    const auto side = [x, z](const std::array<float, 3> &p, const std::array<float, 3> &q) {
        return (q[0] - p[0]) * (z - p[2]) - (q[2] - p[2]) * (x - p[0]);
    };
    const float ab = side(a, b), bc = side(b, c), ca = side(c, a);
    const bool hasBelow = ab < 0 || bc < 0 || ca < 0;
    const bool hasAbove = ab > 0 || bc > 0 || ca > 0;
    return !(hasBelow && hasAbove);
}

// The triangle's height at a place across the map that it covers.
float heightOn(const WaterTriangle &triangle, float x, float z)
{
    const auto &[a, b, c] = triangle.corners;
    const float area = (b[0] - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (b[2] - a[2]);
    if (area == 0)
        return (a[1] + b[1] + c[1]) / 3;
    const float toB = ((x - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (z - a[2])) / area;
    const float toC = ((b[0] - a[0]) * (z - a[2]) - (x - a[0]) * (b[2] - a[2])) / area;
    return a[1] + (b[1] - a[1]) * toB + (c[1] - a[1]) * toC;
}

// For a pond so small that its planes lie between the ground's points: the points around where they
// show over the ground that are lower than them, with the planes' height there.
std::map<std::uint32_t, float> pondPoints(const WaterBody &body,
                                          std::span<const WaterTriangle> water,
                                          const PlayfieldGround &ground)
{
    constexpr int Steps = 8; // along each side of a triangle, between the places looked at
    std::map<std::uint32_t, float> points;
    for (const std::size_t i : body.triangles) {
        const auto &[a, b, c] = water[i].corners;
        for (int toB = 0; toB <= Steps; ++toB) {
            for (int toC = 0; toB + toC <= Steps; ++toC) {
                std::array<float, 3> place{};
                for (std::size_t k = 0; k < 3; ++k)
                    place[k] = a[k] + (b[k] - a[k]) * float(toB) / Steps
                            + (c[k] - a[k]) * float(toC) / Steps;
                const auto &[x, level, z] = place;
                if (x < 0 || z < 0 || level <= groundHeightAt(ground, x, z))
                    continue;
                const auto column = std::uint32_t(x / ground.cellSize);
                const auto row = std::uint32_t(z / ground.cellSize);
                for (const std::uint32_t r : {row, row + 1}) {
                    for (const std::uint32_t p : {column, column + 1}) {
                        if (p < ground.gridWidth && r < ground.gridHeight
                            && ground.heights[std::size_t(r) * ground.gridWidth + p] < level)
                            points.emplace(r * ground.gridWidth + p, level);
                    }
                }
            }
        }
    }
    return points;
}

} // namespace

std::vector<WaterBody> findWaterBodies(std::span<const WaterTriangle> water,
                                       const PlayfieldGround &ground, int reach)
{
    // Still triangles of one type that share a corner lie in one body.
    Sets sets(water.size());
    std::map<std::tuple<std::uint32_t, long, long, long>, std::size_t> corners;
    for (std::size_t i = 0; i < water.size(); ++i) {
        if (!isStill(water[i]))
            continue;
        for (const std::array<float, 3> &corner : water[i].corners) {
            const auto key = std::tuple(water[i].type, std::lround(corner[0] * 100),
                                        std::lround(corner[1] * 10), std::lround(corner[2] * 100));
            const auto [known, added] = corners.try_emplace(key, i);
            if (!added)
                sets.join(i, known->second);
        }
    }
    std::vector<WaterBody> bodies;
    std::map<std::size_t, std::size_t> bodyOf; // by a set's representative
    for (std::size_t i = 0; i < water.size(); ++i) {
        if (!isStill(water[i]))
            continue;
        const auto [entry, added] = bodyOf.try_emplace(sets.find(i), bodies.size());
        if (added) {
            bodies.emplace_back();
            bodies.back().type = water[i].type;
        }
        bodies[entry->second].triangles.push_back(i);
    }
    for (WaterBody &body : bodies) {
        double sum = 0;
        body.lowest = water[body.triangles.front()].corners[0][1];
        body.highest = body.lowest;
        for (const std::size_t i : body.triangles) {
            for (const std::array<float, 3> &corner : water[i].corners) {
                sum += corner[1];
                body.lowest = std::min(body.lowest, corner[1]);
                body.highest = std::max(body.highest, corner[1]);
            }
        }
        body.level = float(sum / double(body.triangles.size() * 3));
    }

    // The ground's points under each body's planes, and the planes' height there: the level of
    // the liquid at that place. A river's planes step down along it, so it has no one level.
    const std::uint32_t width = ground.gridWidth;
    const std::uint32_t height = ground.gridHeight;
    const float cell = ground.cellSize;
    std::vector<std::int32_t> planeOf(std::size_t(width) * height, -1);
    std::vector<float> levelAt(planeOf.size(), 0);
    for (std::size_t b = 0; b < bodies.size(); ++b) {
        for (const std::size_t i : bodies[b].triangles) {
            const auto &[p, q, r] = water[i].corners;
            const auto first = [cell](float u, float v, float w) {
                return std::max(0, int(std::floor(std::min({u, v, w}) / cell)));
            };
            const auto last = [cell](float u, float v, float w, std::uint32_t count) {
                return std::min(int(count) - 1, int(std::ceil(std::max({u, v, w}) / cell)));
            };
            for (int row = first(p[2], q[2], r[2]); row <= last(p[2], q[2], r[2], height); ++row) {
                for (int column = first(p[0], q[0], r[0]); column <= last(p[0], q[0], r[0], width);
                     ++column) {
                    const std::size_t point = std::size_t(row) * width + std::size_t(column);
                    const float x = float(column) * cell, z = float(row) * cell;
                    if (!covers(water[i], x, z))
                        continue;
                    const float level = heightOn(water[i], x, z);
                    if (planeOf[point] < 0 || levelAt[point] < level) {
                        planeOf[point] = std::int32_t(b);
                        levelAt[point] = level;
                    }
                }
            }
        }
    }

    // Each body's liquid: the low ground joined to its planes, Reach points past them at most;
    // low ground farther on is where it spills. Past the planes, the level is that of the place
    // it was reached from.
    std::vector<std::int32_t> liquidOf(planeOf.size(), -1);
    std::vector<float> surfaceAt = levelAt; // the level of the liquid each point is in
    std::vector<float> spillLevel(planeOf.size(), 0); // at spill points, the level spilling
    for (std::size_t b = 0; b < bodies.size(); ++b) {
        WaterBody &body = bodies[b];
        std::vector<int> past(planeOf.size(), -1); // points past the planes; -1 not reached
        std::vector<char> spilt(planeOf.size(), 0);
        std::vector<float> level(planeOf.size(), 0); // this body's, where it has reached
        std::deque<std::uint32_t> next;
        for (std::uint32_t point = 0; point < planeOf.size(); ++point) {
            if (planeOf[point] == std::int32_t(b) && ground.heights[point] < levelAt[point]) {
                past[point] = 0;
                level[point] = levelAt[point];
                next.push_back(point);
            }
        }
        if (next.empty()) {
            for (const auto &[point, here] : pondPoints(body, water, ground)) {
                if (planeOf[point] >= 0 || past[point] >= 0)
                    continue;
                past[point] = 0;
                level[point] = here;
                next.push_back(point);
            }
        }
        std::vector<std::uint32_t> spills;
        while (!next.empty()) {
            const std::uint32_t point = next.front();
            next.pop_front();
            body.points.push_back(point);
            body.levels.push_back(level[point]);
            if (liquidOf[point] < 0) {
                liquidOf[point] = std::int32_t(b);
                surfaceAt[point] = level[point];
            }
            const std::uint32_t column = point % width;
            const std::uint32_t row = point / width;
            const std::array<std::array<int, 2>, 4> steps{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};
            for (const auto &[dc, dr] : steps) {
                const int c = int(column) + dc, r = int(row) + dr;
                if (c < 0 || r < 0 || c >= int(width) || r >= int(height))
                    continue;
                const std::uint32_t other = std::uint32_t(r) * width + std::uint32_t(c);
                if (past[other] >= 0 || spilt[other])
                    continue;
                if (planeOf[other] >= 0 && planeOf[other] != std::int32_t(b)) {
                    // Another body's planes: its own liquid. If it lies lower, this runs into it
                    // straight away: a short fall, which is a spill too.
                    if (levelAt[other] < level[point] - Below
                        && ground.heights[other] < level[point]) {
                        spilt[other] = 1;
                        level[other] = level[point];
                        spillLevel[other] = level[point];
                        spills.push_back(other);
                    }
                    continue;
                }
                const bool onPlanes = planeOf[other] == std::int32_t(b);
                const float here = onPlanes ? levelAt[other] : level[point];
                if (ground.heights[other] >= here)
                    continue;
                const int far = onPlanes ? 0 : past[point] + 1;
                level[other] = here;
                if (far > reach) {
                    spilt[other] = 1;
                    spillLevel[other] = here;
                    spills.push_back(other);
                    continue;
                }
                past[other] = far;
                next.push_back(other);
            }
        }
        // Neighbouring spill points are one spill.
        std::vector<char> grouped(planeOf.size(), 0);
        for (const std::uint32_t start : spills) {
            if (grouped[start])
                continue;
            std::vector<std::uint32_t> group;
            std::vector<std::uint32_t> open{start};
            grouped[start] = 1;
            while (!open.empty()) {
                const std::uint32_t point = open.back();
                open.pop_back();
                group.push_back(point);
                for (int dr = -1; dr <= 1; ++dr) {
                    for (int dc = -1; dc <= 1; ++dc) {
                        const int c = int(point % width) + dc, r = int(point / width) + dr;
                        if (c < 0 || r < 0 || c >= int(width) || r >= int(height))
                            continue;
                        const std::uint32_t other = std::uint32_t(r) * width + std::uint32_t(c);
                        if (spilt[other] && !grouped[other]) {
                            grouped[other] = 1;
                            open.push_back(other);
                        }
                    }
                }
            }
            // Only a way out is a spill: the low ground must go on to another body, or off the
            // map. Low ground that ends in rising ground is a pocket that the body fills.
            std::vector<std::uint32_t> beyond;
            std::vector<char> seen(planeOf.size(), 0);
            for (const std::uint32_t point : group)
                seen[point] = 1;
            std::vector<std::uint32_t> open2 = group;
            // One that runs straight onto another body's planes is already there.
            bool leaves = std::ranges::any_of(group, [&planeOf, b](std::uint32_t point) {
                return planeOf[point] >= 0 && planeOf[point] != std::int32_t(b);
            });
            while (!open2.empty() && !leaves) {
                const std::uint32_t point = open2.back();
                open2.pop_back();
                beyond.push_back(point);
                const std::array<std::array<int, 2>, 4> steps{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};
                for (const auto &[dc, dr] : steps) {
                    const int c = int(point % width) + dc, r = int(point / width) + dr;
                    if (c < 0 || r < 0 || c >= int(width) || r >= int(height)) {
                        leaves = true; // off the map
                        break;
                    }
                    const std::uint32_t other = std::uint32_t(r) * width + std::uint32_t(c);
                    if (seen[other] || past[other] >= 0 || ground.heights[other] >= level[point])
                        continue;
                    if (planeOf[other] >= 0 && planeOf[other] != std::int32_t(b)) {
                        leaves = true; // into another body
                        break;
                    }
                    seen[other] = 1;
                    level[other] = level[point];
                    open2.push_back(other);
                }
            }
            if (leaves) {
                body.spills.push_back(std::move(group));
            } else {
                for (const std::uint32_t point : beyond) {
                    body.points.push_back(point);
                    body.levels.push_back(level[point]);
                    if (liquidOf[point] < 0) {
                        liquidOf[point] = std::int32_t(b);
                        surfaceAt[point] = level[point];
                    }
                }
            }
        }
    }

    // Where each spill runs: down the ground, the steepest way, until it reaches a lower body.
    for (std::size_t b = 0; b < bodies.size(); ++b) {
        WaterBody &body = bodies[b];
        for (const std::vector<std::uint32_t> &spill : body.spills) {
            std::uint32_t point = *std::ranges::min_element(
                    spill, {}, [&ground](std::uint32_t p) { return ground.heights[p]; });
            const float from = body.spillLevels.emplace_back(spillLevel[point]);
            std::optional<std::size_t> into;
            for (int step = 0; step < Downhill && !into; ++step) {
                const std::int32_t found = liquidOf[point] >= 0 ? liquidOf[point] : planeOf[point];
                if (found >= 0 && found != std::int32_t(b) && surfaceAt[point] < from - Below) {
                    into = std::size_t(found);
                    break;
                }
                std::uint32_t lowest = point;
                for (int dr = -1; dr <= 1; ++dr) {
                    for (int dc = -1; dc <= 1; ++dc) {
                        const int c = int(point % width) + dc, r = int(point / width) + dr;
                        if (c < 0 || r < 0 || c >= int(width) || r >= int(height))
                            continue;
                        const std::uint32_t other = std::uint32_t(r) * width + std::uint32_t(c);
                        if (ground.heights[other] < ground.heights[lowest])
                            lowest = other;
                    }
                }
                if (lowest == point)
                    break; // a hollow: it pools there
                point = lowest;
            }
            body.spillsInto.push_back(into);
        }
    }
    return bodies;
}

std::vector<WaterStretch> findWaterStretches(std::span<const WaterBody> bodies)
{
    Sets sets(bodies.size());
    std::vector<char> joined(bodies.size(), 0);
    for (std::size_t b = 0; b < bodies.size(); ++b) {
        for (const std::optional<std::size_t> &into : bodies[b].spillsInto) {
            if (into) {
                sets.join(b, *into);
                joined[b] = joined[*into] = 1;
            }
        }
    }
    std::vector<WaterStretch> stretches;
    std::map<std::size_t, std::size_t> stretchOf;
    for (std::size_t b = 0; b < bodies.size(); ++b) {
        if (!joined[b])
            continue;
        const auto [entry, added] = stretchOf.try_emplace(sets.find(b), stretches.size());
        if (added)
            stretches.emplace_back();
        stretches[entry->second].bodies.push_back(b);
    }
    return stretches;
}

} // namespace neweden

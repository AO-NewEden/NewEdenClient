// SPDX-License-Identifier: GPL-3.0-only
#include "river_path.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <unordered_map>
#include <utility>

namespace neweden {

namespace {

constexpr float Infinite = std::numeric_limits<float>::infinity();
constexpr int SmoothPasses = 4; // times the line through the ground's points is evened out
constexpr float BankSteps = 8; // looks for the bank this many times in a ground cell

// The body's wet points, for finding the way through them.
struct Water
{
    const WaterBody &body;
    const PlayfieldGround &ground;
    std::unordered_map<std::uint32_t, std::size_t> indexOf; // of each wet point, into the body's
    std::vector<float> shore; // metres from each wet point to the nearest dry ground

    bool isWet(std::int64_t column, std::int64_t row) const
    {
        return column >= 0 && row >= 0 && column < ground.gridWidth && row < ground.gridHeight
                && indexOf.contains(std::uint32_t(row) * ground.gridWidth + std::uint32_t(column));
    }
};

struct Neighbour
{
    std::size_t index;
    float length;
};

// A wet point's wet neighbours, also the diagonal ones.
std::vector<Neighbour> neighboursOf(const Water &water, std::size_t index)
{
    const std::uint32_t point = water.body.points[index];
    const auto column = std::int64_t(point % water.ground.gridWidth);
    const auto row = std::int64_t(point / water.ground.gridWidth);
    std::vector<Neighbour> found;
    for (std::int64_t dr = -1; dr <= 1; ++dr) {
        for (std::int64_t dc = -1; dc <= 1; ++dc) {
            if ((dr == 0 && dc == 0) || !water.isWet(column + dc, row + dr))
                continue;
            const auto other = std::uint32_t(row + dr) * water.ground.gridWidth
                    + std::uint32_t(column + dc);
            found.push_back({water.indexOf.at(other),
                             water.ground.cellSize * (dr != 0 && dc != 0 ? std::sqrt(2.0f) : 1.0f)});
        }
    }
    return found;
}

using Reached = std::pair<float, std::size_t>; // how far, and the point's index

// How far each wet point is from dry ground, through the water.
std::vector<float> shoreDistances(const Water &water)
{
    std::vector<float> shore(water.body.points.size(), Infinite);
    std::priority_queue<Reached, std::vector<Reached>, std::greater<>> open;
    for (std::size_t i = 0; i < water.body.points.size(); ++i) {
        const std::uint32_t point = water.body.points[i];
        const auto column = std::int64_t(point % water.ground.gridWidth);
        const auto row = std::int64_t(point / water.ground.gridWidth);
        if (water.isWet(column - 1, row) && water.isWet(column + 1, row)
            && water.isWet(column, row - 1) && water.isWet(column, row + 1))
            continue;
        shore[i] = water.ground.cellSize / 2;
        open.emplace(shore[i], i);
    }
    while (!open.empty()) {
        const auto [distance, index] = open.top();
        open.pop();
        if (distance > shore[index])
            continue;
        for (const Neighbour &next : neighboursOf(water, index)) {
            if (distance + next.length < shore[next.index]) {
                shore[next.index] = distance + next.length;
                open.emplace(shore[next.index], next.index);
            }
        }
    }
    return shore;
}

// The wet points from the one farthest up the water down to the end, along the middle of the
// water: the way through it that keeps farthest from its shores.
std::vector<std::size_t> middleLine(const Water &water, std::size_t end)
{
    std::vector<float> cost(water.body.points.size(), Infinite);
    std::vector<float> length(water.body.points.size(), 0);
    std::vector<std::size_t> towardsEnd(water.body.points.size(), end);
    std::priority_queue<Reached, std::vector<Reached>, std::greater<>> open;
    cost[end] = 0;
    open.emplace(0.0f, end);
    while (!open.empty()) {
        const auto [reached, index] = open.top();
        open.pop();
        if (reached > cost[index])
            continue;
        for (const Neighbour &next : neighboursOf(water, index)) {
            // Dearer near the shore, by the square: the cheapest way runs down the middle.
            const float clear = (water.shore[index] + water.shore[next.index]) / 2;
            const float step = next.length / (clear * clear);
            if (reached + step < cost[next.index]) {
                cost[next.index] = reached + step;
                length[next.index] = length[index] + next.length;
                towardsEnd[next.index] = index;
                open.emplace(cost[next.index], next.index);
            }
        }
    }
    std::size_t farthest = end;
    for (std::size_t i = 0; i < length.size(); ++i) {
        if (cost[i] < Infinite && length[i] > length[farthest])
            farthest = i;
    }
    std::vector<std::size_t> line{farthest};
    while (line.back() != end)
        line.push_back(towardsEnd[line.back()]);
    return line;
}

using Place = std::array<float, 2>; // x and z

// The line evened out, with a point every step metres along it. Its ends stay.
std::vector<Place> evenedOut(std::vector<Place> line, float step)
{
    for (int pass = 0; pass < SmoothPasses; ++pass) {
        const std::vector<Place> before = line;
        for (std::size_t i = 1; i + 1 < line.size(); ++i) {
            for (std::size_t axis = 0; axis < 2; ++axis)
                line[i][axis] = 0.5f * before[i][axis]
                        + 0.25f * (before[i - 1][axis] + before[i + 1][axis]);
        }
    }
    if (line.size() < 2)
        return line;
    std::vector<Place> spaced{line.front()};
    float left = step; // metres to go to the next point
    for (std::size_t i = 0; i + 1 < line.size(); ++i) {
        const float dx = line[i + 1][0] - line[i][0], dz = line[i + 1][1] - line[i][1];
        const float piece = std::hypot(dx, dz);
        float at = 0;
        while (piece - at >= left) {
            at += left;
            spaced.push_back({line[i][0] + dx * at / piece, line[i][1] + dz * at / piece});
            left = step;
        }
        left -= piece - at;
    }
    if (std::hypot(spaced.back()[0] - line.back()[0], spaced.back()[1] - line.back()[1])
        > step / 2)
        spaced.push_back(line.back());
    else
        spaced.back() = line.back();
    return spaced;
}

// Metres from a place to the bank in a direction: to where the ground reaches the level.
float bankFrom(const PlayfieldGround &ground, const Place &from, const Place &direction, float level,
               float farthest)
{
    const float step = ground.cellSize / BankSteps;
    float reached = 0;
    while (reached < farthest) {
        const float next = reached + step;
        if (groundHeightAt(ground, from[0] + direction[0] * next, from[1] + direction[1] * next)
            >= level)
            break;
        reached = next;
    }
    return reached;
}

} // namespace

std::vector<RiverPath> findRiverPaths(std::span<const WaterBody> bodies,
                                      const PlayfieldGround &ground, float widest, float largeDrop)
{
    std::vector<RiverPath> paths;
    for (std::size_t b = 0; b < bodies.size(); ++b) {
        const WaterBody &body = bodies[b];
        if (body.spills.empty() || body.points.empty())
            continue;
        Water water{body, ground, {}, {}};
        for (std::size_t i = 0; i < body.points.size(); ++i)
            water.indexOf.emplace(body.points[i], i);
        water.shore = shoreDistances(water);
        const auto placeOf = [&ground](std::uint32_t point) {
            return Place{float(point % ground.gridWidth) * ground.cellSize,
                         float(point / ground.gridWidth) * ground.cellSize};
        };
        for (std::size_t s = 0; s < body.spills.size(); ++s) {
            if (body.spills[s].empty())
                continue;
            // It ends at its wet point nearest to the middle of the spill.
            Place middle{0, 0};
            for (const std::uint32_t point : body.spills[s]) {
                middle[0] += placeOf(point)[0] / float(body.spills[s].size());
                middle[1] += placeOf(point)[1] / float(body.spills[s].size());
            }
            std::size_t end = 0;
            float nearest = Infinite;
            for (std::size_t i = 0; i < body.points.size(); ++i) {
                const Place place = placeOf(body.points[i]);
                const float distance = std::hypot(place[0] - middle[0], place[1] - middle[1]);
                if (distance < nearest) {
                    nearest = distance;
                    end = i;
                }
            }
            const std::vector<std::size_t> line = middleLine(water, end);
            std::vector<Place> places;
            for (const std::size_t index : line)
                places.push_back(placeOf(body.points[index]));
            places = evenedOut(std::move(places), ground.cellSize);
            if (places.size() < 2)
                continue;

            RiverPath path;
            path.body = b;
            path.spill = s;
            path.into = body.spillsInto[s];
            for (std::size_t i = 0; i < places.size(); ++i) {
                const Place &before = places[i > 0 ? i - 1 : 0];
                const Place &after = places[std::min(i + 1, places.size() - 1)];
                const float length = std::hypot(after[0] - before[0], after[1] - before[1]);
                RiverPath::Point point;
                point.x = places[i][0];
                point.z = places[i][1];
                point.way = {(after[0] - before[0]) / length, (after[1] - before[1]) / length};
                // The water's level there is that of the nearest wet point of the ground.
                const auto column = std::uint32_t(std::lround(point.x / ground.cellSize));
                const auto row = std::uint32_t(std::lround(point.z / ground.cellSize));
                const auto found = water.indexOf.find(row * ground.gridWidth + column);
                point.level = found != water.indexOf.end() ? body.levels[found->second]
                                                           : body.levels[end];
                const Place across{-point.way[1], point.way[0]};
                point.left = bankFrom(ground, places[i], across, point.level, widest);
                point.right = bankFrom(ground, places[i], {-across[0], -across[1]}, point.level,
                                       widest);
                path.points.push_back(point);
            }
            // Only its channel is the waterway: from its end upstream to where it's wider than a
            // river.
            std::size_t first = path.points.size() - 1;
            while (first > 0
                   && path.points[first - 1].left + path.points[first - 1].right <= widest)
                --first;
            path.points.erase(path.points.begin(), path.points.begin() + std::ptrdiff_t(first));
            if (path.points.size() < 2)
                continue;
            if (path.into) {
                path.drop = std::max(body.spillLevels[s] - bodies[*path.into].level, 0.0f);
                path.end = path.drop >= largeDrop ? RiverPath::End::Drop : RiverPath::End::Level;
            }
            paths.push_back(std::move(path));
        }
    }
    return paths;
}

} // namespace neweden

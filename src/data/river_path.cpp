// SPDX-License-Identifier: GPL-3.0-only
#include "river_path.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <queue>
#include <set>
#include <unordered_map>
#include <utility>

namespace neweden {

namespace {

constexpr float Infinite = std::numeric_limits<float>::infinity();
constexpr float RunsDown = 0.5f; // metres that the level of water that spills nowhere falls by if it runs
constexpr int SmoothPasses = 4; // times the line through the ground's points is evened out
constexpr float BankSteps = 8; // looks for the bank this many times in a ground cell
constexpr float AlongNetwork = 0.01f; // of a step's cost, where the network already runs
constexpr int NoIsland = -1;
constexpr float Fallen = 0.03f; // metres below the body's highest level, from which its water runs
constexpr std::size_t LipPoints = 3; // of a reach, before a fall, that are one however wide the lake
constexpr float BankReach = 4; // times the widest a river may be, that a bank is looked for

// The body's wet points, for finding the ways through them.
struct Water
{
    const WaterBody &body;
    const PlayfieldGround &ground;
    std::unordered_map<std::uint32_t, std::size_t> indexOf; // of each wet point, into the body's
    std::vector<float> shore; // metres from each wet point to the nearest dry ground
    // Which island that nearest dry ground is part of; NoIsland if it's the land around the body.
    std::vector<int> island;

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
using Open = std::priority_queue<Reached, std::vector<Reached>, std::greater<>>;

// How far each wet point is from dry ground, through the water, and whether that ground is an
// island: dry ground with the body's water all around it.
void findShores(Water &water)
{
    // The dry points in a box around the body, in groups of neighbours. A group that reaches the
    // box's edge is the land around the body; the others are islands.
    std::int64_t firstColumn = water.ground.gridWidth, lastColumn = 0;
    std::int64_t firstRow = water.ground.gridHeight, lastRow = 0;
    for (const std::uint32_t point : water.body.points) {
        firstColumn = std::min<std::int64_t>(firstColumn, point % water.ground.gridWidth);
        lastColumn = std::max<std::int64_t>(lastColumn, point % water.ground.gridWidth);
        firstRow = std::min<std::int64_t>(firstRow, point / water.ground.gridWidth);
        lastRow = std::max<std::int64_t>(lastRow, point / water.ground.gridWidth);
    }
    --firstColumn, --firstRow, ++lastColumn, ++lastRow;
    const std::int64_t across = lastColumn - firstColumn + 1, down = lastRow - firstRow + 1;
    constexpr int Unseen = -2;
    std::vector<int> group(std::size_t(across * down), Unseen);
    const auto groupAt = [&](std::int64_t column, std::int64_t row) -> int & {
        return group[std::size_t((row - firstRow) * across + (column - firstColumn))];
    };
    int islands = 0;
    for (std::int64_t row = firstRow; row <= lastRow; ++row) {
        for (std::int64_t column = firstColumn; column <= lastColumn; ++column) {
            if (water.isWet(column, row) || groupAt(column, row) != Unseen)
                continue;
            std::vector<std::pair<std::int64_t, std::int64_t>> found{{column, row}};
            bool reachesEdge = false;
            groupAt(column, row) = islands;
            for (std::size_t i = 0; i < found.size(); ++i) {
                const auto [c, r] = found[i];
                reachesEdge = reachesEdge || c == firstColumn || c == lastColumn || r == firstRow
                        || r == lastRow;
                for (const auto &[dc, dr] : {std::pair(1, 0), std::pair(-1, 0), std::pair(0, 1),
                                             std::pair(0, -1)}) {
                    const std::int64_t nc = c + dc, nr = r + dr;
                    if (nc < firstColumn || nc > lastColumn || nr < firstRow || nr > lastRow
                        || water.isWet(nc, nr) || groupAt(nc, nr) != Unseen)
                        continue;
                    groupAt(nc, nr) = islands;
                    found.emplace_back(nc, nr);
                }
            }
            if (reachesEdge) {
                for (const auto &[c, r] : found)
                    groupAt(c, r) = NoIsland;
            } else {
                ++islands;
            }
        }
    }

    water.shore.assign(water.body.points.size(), Infinite);
    water.island.assign(water.body.points.size(), NoIsland);
    Open open;
    for (std::size_t i = 0; i < water.body.points.size(); ++i) {
        const std::uint32_t point = water.body.points[i];
        const auto column = std::int64_t(point % water.ground.gridWidth);
        const auto row = std::int64_t(point / water.ground.gridWidth);
        bool isShore = false;
        for (const auto &[dc, dr] : {std::pair(1, 0), std::pair(-1, 0), std::pair(0, 1),
                                     std::pair(0, -1)}) {
            if (water.isWet(column + dc, row + dr))
                continue;
            isShore = true;
            water.island[i] = std::max(water.island[i], groupAt(column + dc, row + dr));
        }
        if (isShore) {
            water.shore[i] = water.ground.cellSize / 2;
            open.emplace(water.shore[i], i);
        }
    }
    while (!open.empty()) {
        const auto [distance, index] = open.top();
        open.pop();
        if (distance > water.shore[index])
            continue;
        for (const Neighbour &next : neighboursOf(water, index)) {
            if (distance + next.length < water.shore[next.index]) {
                water.shore[next.index] = distance + next.length;
                water.island[next.index] = water.island[index];
                open.emplace(water.shore[next.index], next.index);
            }
        }
    }
}

// What a step through the water costs: dearer near the shore, by the square, so that the cheapest
// way runs down the middle; and next to nothing where the network already runs, so that a new way
// joins it and stays on it.
float stepCost(const Water &water, std::size_t from, const Neighbour &to,
               const std::vector<char> &onNetwork)
{
    const float clear = (water.shore[from] + water.shore[to.index]) / 2;
    const float cost = to.length / (clear * clear);
    return onNetwork[from] && onNetwork[to.index] ? cost * AlongNetwork : cost;
}

// The wet points from one to another along the middle of the water, not through the blocked
// ones. Empty if there is no way.
std::vector<std::size_t> route(const Water &water, std::size_t from, std::size_t to,
                               const std::vector<char> &onNetwork,
                               const std::vector<char> &blocked)
{
    std::vector<float> cost(water.body.points.size(), Infinite);
    std::vector<std::size_t> cameFrom(water.body.points.size(), from);
    Open open;
    cost[from] = 0;
    open.emplace(0.0f, from);
    while (!open.empty()) {
        const auto [reached, index] = open.top();
        open.pop();
        if (reached > cost[index])
            continue;
        if (index == to)
            break;
        for (const Neighbour &next : neighboursOf(water, index)) {
            if (blocked[next.index])
                continue;
            const float step = reached + stepCost(water, index, next, onNetwork);
            if (step < cost[next.index]) {
                cost[next.index] = step;
                cameFrom[next.index] = index;
                open.emplace(step, next.index);
            }
        }
    }
    if (cost[to] == Infinite)
        return {};
    std::vector<std::size_t> way{to};
    while (way.back() != from)
        way.push_back(cameFrom[way.back()]);
    std::ranges::reverse(way);
    return way;
}

// The wet point from which the way down the middle of the water to a point is longest: the
// body's far end.
std::size_t farEndFrom(const Water &water, std::size_t end)
{
    const std::vector<char> none(water.body.points.size(), 0);
    std::vector<float> cost(water.body.points.size(), Infinite);
    std::vector<float> length(water.body.points.size(), 0);
    Open open;
    cost[end] = 0;
    open.emplace(0.0f, end);
    while (!open.empty()) {
        const auto [reached, index] = open.top();
        open.pop();
        if (reached > cost[index])
            continue;
        for (const Neighbour &next : neighboursOf(water, index)) {
            const float step = reached + stepCost(water, index, next, none);
            if (step < cost[next.index]) {
                cost[next.index] = step;
                length[next.index] = length[index] + next.length;
                open.emplace(step, next.index);
            }
        }
    }
    std::size_t farthest = end;
    for (std::size_t i = 0; i < length.size(); ++i) {
        if (cost[i] < Infinite && length[i] > length[farthest])
            farthest = i;
    }
    return farthest;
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
    if (spaced.size() > 1
        && std::hypot(spaced.back()[0] - line.back()[0], spaced.back()[1] - line.back()[1])
                   <= step / 2)
        spaced.back() = line.back();
    else
        spaced.push_back(line.back());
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

Place placeOf(const PlayfieldGround &ground, std::uint32_t point)
{
    return {float(point % ground.gridWidth) * ground.cellSize,
            float(point / ground.gridWidth) * ground.cellSize};
}

// The body's wet point nearest to the middle of some of the ground's points.
std::size_t nearestTo(const Water &water, std::span<const std::uint32_t> points)
{
    Place middle{0, 0};
    for (const std::uint32_t point : points) {
        middle[0] += placeOf(water.ground, point)[0] / float(points.size());
        middle[1] += placeOf(water.ground, point)[1] / float(points.size());
    }
    std::size_t found = 0;
    float nearest = Infinite;
    for (std::size_t i = 0; i < water.body.points.size(); ++i) {
        const Place place = placeOf(water.ground, water.body.points[i]);
        const float distance = std::hypot(place[0] - middle[0], place[1] - middle[1]);
        if (distance < nearest) {
            nearest = distance;
            found = i;
        }
    }
    return found;
}

// The body's points on the playfield's edge whose level is no higher than this, in groups of
// neighbouring ones, as indices into its points.
std::vector<std::vector<std::size_t>> edgesOf(const Water &water, float highest)
{
    std::vector<char> isOpen(water.body.points.size(), 0);
    for (std::size_t i = 0; i < isOpen.size(); ++i) {
        const std::uint32_t column = water.body.points[i] % water.ground.gridWidth;
        const std::uint32_t row = water.body.points[i] / water.ground.gridWidth;
        isOpen[i] = water.body.levels[i] <= highest
                && (column == 0 || row == 0 || column + 1 == water.ground.gridWidth
                    || row + 1 == water.ground.gridHeight);
    }
    std::vector<std::vector<std::size_t>> edges;
    for (std::size_t i = 0; i < isOpen.size(); ++i) {
        if (!isOpen[i])
            continue;
        isOpen[i] = 0;
        std::vector<std::size_t> &edge = edges.emplace_back(1, i);
        for (std::size_t k = 0; k < edge.size(); ++k) {
            for (const Neighbour &next : neighboursOf(water, edge[k])) {
                if (isOpen[next.index]) {
                    isOpen[next.index] = 0;
                    edge.push_back(next.index);
                }
            }
        }
    }
    return edges;
}

// Whether a body's water stands still: it's level, no other water runs into it, and it runs into
// none. Lower ground beside it with no water on it, as behind a wall, is no way out.
bool standsStill(std::span<const WaterBody> bodies, std::size_t body)
{
    const auto &levels = bodies[body].levels;
    if (levels.empty())
        return true;
    const auto [lowest, highest] = std::ranges::minmax(levels);
    if (highest - lowest >= RunsDown)
        return false;
    for (std::size_t b = 0; b < bodies.size(); ++b) {
        for (const std::optional<std::size_t> &into : bodies[b].spillsInto) {
            if (into && (b == body || *into == body))
                return false;
        }
    }
    return true;
}

} // namespace

RiverNetwork findRiverNetwork(std::span<const WaterBody> bodies, const PlayfieldGround &ground,
                              float widest, float largeDrop)
{
    RiverNetwork network;
    for (std::size_t b = 0; b < bodies.size(); ++b) {
        const WaterBody &body = bodies[b];
        if (body.points.empty())
            continue;
        if (standsStill(bodies, b))
            continue;
        Water water{body, ground, {}, {}, {}};
        for (std::size_t i = 0; i < body.points.size(); ++i)
            water.indexOf.emplace(body.points[i], i);

        // Where its water leaves it: at each spill.
        std::vector<std::size_t> ends;
        std::vector<std::optional<std::size_t>> endSpills;
        for (std::size_t s = 0; s < body.spills.size(); ++s) {
            if (body.spills[s].empty())
                continue;
            ends.push_back(nearestTo(water, body.spills[s]));
            endSpills.push_back(s);
        }
        // Water that spills nowhere still runs if its planes slope: on out of the playfield where it
        // reaches the edge in the lower half of its levels (higher up it comes in there), or else to
        // where they are lowest.
        std::vector<std::vector<std::size_t>> endEdges(ends.size());
        if (ends.empty()) {
            const auto [lowest, highest] = std::ranges::minmax_element(body.levels);
            if (*highest - *lowest < RunsDown)
                continue;
            for (std::vector<std::size_t> &edge : edgesOf(water, (*lowest + *highest) / 2)) {
                std::vector<std::uint32_t> points;
                for (const std::size_t index : edge)
                    points.push_back(body.points[index]);
                ends.push_back(nearestTo(water, points));
                endEdges.push_back(std::move(edge));
            }
            if (ends.empty()) {
                ends.push_back(std::size_t(lowest - body.levels.begin()));
                endEdges.emplace_back();
            }
            endSpills.assign(ends.size(), std::nullopt);
        }
        findShores(water);
        // Where it comes in: where a body above spills into it. With none, it comes from the
        // body's far end, and from the lake there if the body is one.
        std::vector<std::size_t> starts;
        for (const WaterBody &other : bodies) {
            for (std::size_t s = 0; s < other.spills.size(); ++s) {
                if (&other != &body && other.spillsInto[s] == b && !other.spills[s].empty())
                    starts.push_back(nearestTo(water, other.spills[s]));
            }
        }
        const bool fromFarEnd = starts.empty();
        if (fromFarEnd)
            starts.push_back(farEndFrom(water, ends.front()));

        // The ways from each start to each end, as steps from one wet point to the next. A way
        // that comes upon one already found runs on along it: that is where reaches meet.
        std::vector<char> onNetwork(body.points.size(), 0);
        std::vector<std::vector<std::size_t>> nextOf(body.points.size());
        std::vector<std::size_t> comingIn(body.points.size(), 0);
        std::set<std::pair<std::size_t, std::size_t>> steps;
        const auto add = [&](const std::vector<std::size_t> &way) {
            for (std::size_t i = 0; i + 1 < way.size(); ++i) {
                if (steps.contains({way[i], way[i + 1]}) || steps.contains({way[i + 1], way[i]}))
                    continue;
                steps.emplace(way[i], way[i + 1]);
                nextOf[way[i]].push_back(way[i + 1]);
                ++comingIn[way[i + 1]];
            }
            for (const std::size_t index : way)
                onNetwork[index] = 1;
        };
        const std::vector<char> nothingBlocked(body.points.size(), 0);
        for (const std::size_t start : starts) {
            for (const std::size_t end : ends) {
                if (start != end)
                    add(route(water, start, end, onNetwork, nothingBlocked));
            }
        }
        // Around an island the water runs on both sides. For each island the network passes, the
        // way that it would take if its own side of the island were closed is the other side.
        std::set<int> islands;
        for (std::size_t i = 0; i < body.points.size(); ++i) {
            if (onNetwork[i] && water.island[i] != NoIsland)
                islands.insert(water.island[i]);
        }
        for (const int island : islands) {
            std::vector<char> blocked(body.points.size(), 0);
            for (std::size_t i = 0; i < body.points.size(); ++i)
                blocked[i] = onNetwork[i] && water.island[i] == island;
            for (const std::size_t index : starts)
                blocked[index] = 0;
            for (const std::size_t index : ends)
                blocked[index] = 0;
            bool isFound = false;
            for (std::size_t s = 0; s < starts.size() && !isFound; ++s) {
                for (std::size_t e = 0; e < ends.size() && !isFound; ++e) {
                    const std::vector<std::size_t> way =
                            route(water, starts[s], ends[e], onNetwork, blocked);
                    if (!way.empty()) {
                        add(way);
                        isFound = true;
                    }
                }
            }
        }

        // A node is where a way begins or ends, forks or is joined. Between two nodes the steps
        // make one reach.
        const auto isNode = [&](std::size_t index) {
            return nextOf[index].size() != 1 || comingIn[index] != 1
                    || std::ranges::find(starts, index) != starts.end()
                    || std::ranges::find(ends, index) != ends.end();
        };
        std::map<std::size_t, std::size_t> nodeOf; // of a wet point's index, into the network's
        const auto node = [&](std::size_t index) {
            const auto found = nodeOf.find(index);
            if (found != nodeOf.end())
                return found->second;
            const Place place = placeOf(ground, body.points[index]);
            network.nodes.push_back({place[0], place[1]});
            return nodeOf.emplace(index, network.nodes.size() - 1).first->second;
        };
        std::vector<RiverPath> found; // the body's channels, of which some are still water
        std::vector<char> runs; // whether each leads to where the water leaves or is lowest
        for (std::size_t first = 0; first < body.points.size(); ++first) {
            if (!onNetwork[first] || !isNode(first))
                continue;
            for (const std::size_t second : nextOf[first]) {
                std::vector<std::size_t> line{first, second};
                while (!isNode(line.back()))
                    line.push_back(nextOf[line.back()].front());
                std::vector<Place> places;
                for (const std::size_t index : line)
                    places.push_back(placeOf(ground, body.points[index]));
                places = evenedOut(std::move(places), ground.cellSize);

                RiverPath reach;
                reach.body = b;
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
                                                               : body.levels[line.back()];
                    const Place across{-point.way[1], point.way[0]};
                    point.left = bankFrom(ground, places[i], across, point.level,
                                          BankReach * widest);
                    point.right = bankFrom(ground, places[i], {-across[0], -across[1]},
                                           point.level, BankReach * widest);
                    reach.points.push_back(point);
                }
                // Only a channel is a waterway: where the water is wider than a river it's lake,
                // and the reach is cut there. Each stretch of channel is a reach of its own, which
                // begins or ends at a node of its own where it was cut.
                std::vector<RiverPath::Point> all = std::move(reach.points);
                // The water's width is the least from bank to bank through the point, whichever
                // way: where the way turns, as around an island's end, its banks aren't across it.
                // And however wide, the water runs where the planes' level has begun to fall
                // below the lake's.
                const auto isChannel = [&](std::size_t i) {
                    if (all[i].left + all[i].right <= widest
                        || all[i].level < body.highest - Fallen)
                        return true;
                    const Place place{all[i].x, all[i].z};
                    const float diagonal = std::sqrt(0.5f);
                    const Place ways[] = {{all[i].way[0], all[i].way[1]},
                                          {diagonal * (all[i].way[0] - all[i].way[1]),
                                           diagonal * (all[i].way[0] + all[i].way[1])},
                                          {diagonal * (all[i].way[0] + all[i].way[1]),
                                           diagonal * (all[i].way[1] - all[i].way[0])}};
                    for (const Place &way : ways) {
                        if (bankFrom(ground, place, way, all[i].level, widest)
                                    + bankFrom(ground, place, {-way[0], -way[1]}, all[i].level,
                                               widest)
                            <= widest)
                            return true;
                    }
                    return false;
                };
                std::vector<char> channel(all.size());
                for (std::size_t i = 0; i < all.size(); ++i)
                    channel[i] = isChannel(i);
                // A lake may be wide right up to where it falls far down, such as over a dam: what
                // falls there is a waterway from just before the lip, as wide as that is.
                const auto end = std::ranges::find(ends, line.back());
                const auto spill = end != ends.end() ? endSpills[std::size_t(end - ends.begin())]
                                                     : std::nullopt;
                if (spill && body.spillsInto[*spill]
                    && body.spillLevels[*spill] - bodies[*body.spillsInto[*spill]].level
                            >= largeDrop) {
                    for (std::size_t i = all.size() - std::min(all.size(), LipPoints);
                         i < all.size(); ++i) {
                        if (channel[i])
                            continue;
                        RiverPath::Point &point = all[i];
                        float left = ground.cellSize, right = ground.cellSize;
                        for (const std::uint32_t over : body.spills[*spill]) {
                            const Place place = placeOf(ground, over);
                            const float across = (place[1] - point.z) * point.way[0]
                                    - (place[0] - point.x) * point.way[1];
                            left = std::max(left, across);
                            right = std::max(right, -across);
                        }
                        point.left = std::min(point.left, left);
                        point.right = std::min(point.right, right);
                        channel[i] = 1;
                    }
                }
                for (std::size_t begin = 0; begin < all.size();) {
                    if (!channel[begin]) {
                        ++begin;
                        continue;
                    }
                    std::size_t last = begin;
                    while (last + 1 < all.size() && channel[last + 1])
                        ++last;
                    if (last > begin) {
                        RiverPath piece;
                        piece.body = b;
                        piece.points.assign(all.begin() + std::ptrdiff_t(begin),
                                            all.begin() + std::ptrdiff_t(last) + 1);
                        const auto cut = [&network](const RiverPath::Point &point) {
                            network.nodes.push_back({point.x, point.z});
                            return network.nodes.size() - 1;
                        };
                        piece.from = begin == 0 ? node(first) : cut(piece.points.front());
                        piece.to = last + 1 == all.size() ? node(line.back())
                                                           : cut(piece.points.back());
                        const bool isLast = last + 1 == all.size() && end != ends.end();
                        if (isLast) {
                            piece.spill = endSpills[std::size_t(end - ends.begin())];
                            piece.edge = endEdges[std::size_t(end - ends.begin())];
                            piece.end = piece.edge.empty() ? RiverPath::End::Level
                                                           : RiverPath::End::Edge;
                            if (piece.spill)
                                piece.into = body.spillsInto[*piece.spill];
                            if (piece.into) {
                                piece.drop = std::max(
                                        body.spillLevels[*piece.spill] - bodies[*piece.into].level,
                                        0.0f);
                                if (piece.drop >= largeDrop)
                                    piece.end = RiverPath::End::Drop;
                            }
                        }
                        found.push_back(std::move(piece));
                        runs.push_back(isLast);
                    }
                    begin = last + 1;
                }
            }
        }

        // A waterway is where water runs: a reach that leads to where the water leaves the body,
        // by itself or through others. Channels that lead into wide water, such as those between
        // a lake's islands, are part of the lake.
        for (bool changed = true; changed;) {
            changed = false;
            for (std::size_t i = 0; i < found.size(); ++i) {
                if (runs[i])
                    continue;
                for (std::size_t other = 0; other < found.size(); ++other) {
                    if (runs[other] && found[other].from == found[i].to) {
                        runs[i] = 1;
                        changed = true;
                        break;
                    }
                }
            }
        }
        for (std::size_t i = 0; i < found.size(); ++i) {
            if (runs[i])
                network.reaches.push_back(std::move(found[i]));
        }
    }

    // Only the nodes that a reach begins or ends at.
    std::vector<std::size_t> newIndex(network.nodes.size(), network.nodes.size());
    std::vector<RiverNode> used;
    const auto keep = [&](std::size_t &index) {
        if (newIndex[index] == network.nodes.size()) {
            newIndex[index] = used.size();
            used.push_back(network.nodes[index]);
        }
        index = newIndex[index];
    };
    for (RiverPath &reach : network.reaches) {
        keep(reach.from);
        keep(reach.to);
    }
    network.nodes = std::move(used);
    return network;
}

float sectionOf(const RiverPath &reach, const PlayfieldGround &ground, float widest)
{
    constexpr int Samples = 9;
    std::vector<float> sections;
    for (const RiverPath::Point &point : reach.points) {
        const float left = std::min(point.left, widest);
        const float width = left + std::min(point.right, widest);
        float depth = 0;
        for (int i = 0; i < Samples; ++i) {
            const float across = left - width * (float(i) + 0.5f) / Samples;
            depth += std::max(point.level
                                      - groundHeightAt(ground, point.x - point.way[1] * across,
                                                       point.z + point.way[0] * across),
                              0.0f);
        }
        sections.push_back(depth / Samples * width);
    }
    if (sections.empty())
        return 0;
    const auto middle = sections.begin() + std::ptrdiff_t(sections.size() / 2);
    std::ranges::nth_element(sections, middle);
    return *middle;
}

} // namespace neweden

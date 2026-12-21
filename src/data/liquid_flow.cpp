// SPDX-License-Identifier: GPL-3.0-only
#include "liquid_flow.h"

#include "liquid_shape.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace neweden {

namespace {

constexpr float Dry = -std::numeric_limits<float>::infinity();
constexpr float Steep = 0.12f; // metres that a liquid rises for each metre before it runs downhill
constexpr int Rounds = 6000; // of solving for the pressure, at most
constexpr double Exact = 1e-5; // the share of the flow that may be missing somewhere
constexpr float Slowest = 0.5f; // metres a second, down a slope
constexpr int SmoothRounds = 14; // evens speeds out over about 10 metres

// How a kind of liquid flows.
struct Kind
{
    std::uint32_t still = 0; // its type
    float fastest = 0; // metres a second
    float evenness = 0; // 1 would leave all but the falls' surroundings nearly still
    float narrow = 0; // points across a bed that all of a pool's flow makes fast; 0: the fastest place
    bool leaves = false; // to the sea, over the map's edge or into lakes; else it sinks evenly
    float reach = 0; // metres from a fall's end to the pool it joins
    float levelReach = 0; // metres between their heights
};

constexpr Kind Lava{StillLiquid::Lava, LiquidFlow::FastestLava, 0.35f, 0, false, 10, 2};
// The game's waterfalls often end some metres above the pool.
constexpr Kind Water{StillLiquid::Plain, LiquidFlow::FastestWater, 1, 9, true, 16, 6};

class FlowFinder
{
public:
    FlowFinder(const Kind &kind, const PlayfieldGround &ground,
               std::span<const WaterTriangle> water, const SeaMap &sea,
               std::span<const RiverEnd> ends)
        : m_kind(kind), m_ground(ground), m_sea(sea), m_width(ground.cellsAcross + 1),
          m_height(ground.cellsDown + 1), m_levels(std::size_t(m_width) * m_height, Dry),
          m_inflow(m_levels.size(), 0), m_exits(m_levels.size(), 0),
          m_pressure(m_levels.size(), 0), m_downhill(m_levels.size())
    {
        for (const WaterTriangle &triangle : water) {
            if (triangle.type == kind.still)
                fill(triangle);
        }
        for (std::uint32_t row = 0; row < m_height; ++row) {
            for (std::uint32_t column = 0; column < m_width; ++column) {
                float &level = m_levels[index(column, row)];
                if (level <= ground.heights[std::size_t(row) * ground.gridWidth + column]
                    || isSea(index(column, row)))
                    level = Dry;
            }
        }
        // The game's falls are flat cards, and our water leaves them for the ground's channels.
        // So it enters a pool where it's drawn to land, if that is known, and else where a card ends.
        const std::vector<std::optional<Drop>> drops =
                kind.leaves ? addFeet(water) : std::vector<std::optional<Drop>>(water.size());
        for (std::size_t i = 0; i < water.size(); ++i) {
            if (water[i].type == kind.still + 1)
                addFall(water[i], drops[i]);
        }
        for (const RiverEnd &end : ends)
            addEnd(end);
        for (std::size_t i = 0; i < m_levels.size(); ++i) {
            if (m_levels[i] != Dry)
                m_downhill[i] = downhillAt(i);
        }
        for (std::size_t i = 0; i < m_levels.size(); ++i) {
            if (isSteep(i))
                addSlope(i);
        }
    }

    LiquidFlow find()
    {
        std::vector<std::array<float, 2>> speeds(m_levels.size());
        std::vector<std::size_t> moving;
        std::vector<char> seen(m_levels.size());
        for (std::size_t start = 0; start < m_levels.size(); ++start) {
            if (m_levels[start] == Dry || seen[start])
                continue;
            if (isSteep(start)) {
                speeds[start] = {m_downhill[start][0] * m_kind.fastest,
                                 m_downhill[start][1] * m_kind.fastest};
                moving.push_back(start);
                continue;
            }
            const std::vector<std::size_t> pool = poolAround(start, seen);
            const bool hasFall = std::ranges::any_of(
                    pool, [this](std::size_t i) { return m_inflow[i] != 0; });
            if (!hasFall)
                continue;
            balance(pool);
            solve(pool);
            findSpeeds(pool, speeds);
            moving.insert(moving.end(), pool.begin(), pool.end());
        }
        if (moving.empty())
            return {};
        smooth(moving, speeds);
        if (m_kind.leaves)
            spread(speeds);
        return {m_width, m_height, std::move(speeds)};
    }

private:
    std::size_t index(std::uint32_t column, std::uint32_t row) const
    {
        return std::size_t(row) * m_width + column;
    }

    bool isSea(std::size_t i) const { return i < m_sea.points.size() && m_sea.points[i].distance > 0; }

    // Notes the liquid's height at every point the triangle covers.
    void fill(const WaterTriangle &triangle)
    {
        const auto &[a, b, c] = triangle.corners;
        const double area = (double(b[0]) - a[0]) * (double(c[2]) - a[2])
                - (double(c[0]) - a[0]) * (double(b[2]) - a[2]);
        if (area == 0)
            return;
        const auto range = [&](std::size_t axis, std::uint32_t count) {
            const auto [low, high] = std::minmax({a[axis], b[axis], c[axis]});
            const float last = float(count - 1);
            return std::pair(
                    std::uint32_t(std::clamp(std::ceil(low / m_ground.cellSize), 0.f, last)),
                    std::uint32_t(std::clamp(std::floor(high / m_ground.cellSize), 0.f, last)));
        };
        const auto [left, right] = range(0, m_width);
        const auto [top, bottom] = range(2, m_height);
        for (std::uint32_t row = top; row <= bottom; ++row) {
            for (std::uint32_t column = left; column <= right; ++column) {
                const double x = double(column) * m_ground.cellSize - a[0];
                const double z = double(row) * m_ground.cellSize - a[2];
                const double toB = (x * (double(c[2]) - a[2]) - z * (double(c[0]) - a[0])) / area;
                const double toC = (z * (double(b[0]) - a[0]) - x * (double(b[2]) - a[2])) / area;
                constexpr double Edge = 1e-4; // no point may fall between two triangles
                if (toB < -Edge || toC < -Edge || toB + toC > 1 + Edge)
                    continue;
                const double level =
                        a[1] + toB * (double(b[1]) - a[1]) + toC * (double(c[1]) - a[1]);
                m_levels[index(column, row)] =
                        std::max(m_levels[index(column, row)], float(level));
            }
        }
    }

    // The point of a pool nearest to the end of a fall, if one lies there at about the same height.
    std::optional<std::size_t> pointNear(const std::array<float, 3> &end) const
    {
        const float column = end[0] / m_ground.cellSize;
        const float row = end[2] / m_ground.cellSize;
        const auto reach = std::int64_t(std::ceil(m_kind.reach / m_ground.cellSize));
        std::optional<std::size_t> nearest;
        float least = std::numeric_limits<float>::max();
        for (std::int64_t r = std::llround(row) - reach; r <= std::llround(row) + reach; ++r) {
            for (std::int64_t c = std::llround(column) - reach; c <= std::llround(column) + reach;
                 ++c) {
                if (r < 0 || c < 0 || r >= std::int64_t(m_height) || c >= std::int64_t(m_width))
                    continue;
                const std::size_t i = index(std::uint32_t(c), std::uint32_t(r));
                const float away = std::hypot(float(c) - column, float(r) - row) * m_ground.cellSize;
                const float above = std::abs(m_levels[i] - end[1]);
                if (m_levels[i] == Dry || above > m_kind.levelReach || away >= m_kind.reach)
                    continue;
                const float far = away + 4 * above; // low falls have both their pools in reach
                if (far < least) {
                    least = far;
                    nearest = i;
                }
            }
        }
        return nearest;
    }

    // The heights of a whole fall's ends.
    struct Drop
    {
        float top = -std::numeric_limits<float>::max();
        float bottom = std::numeric_limits<float>::max();
    };

    // Liquid enters a pool at a fall's low corners, and leaves one at its high corners. With a drop,
    // it's known where it lands, and it only leaves the pool at the top: some falls come down in
    // steps, and those have high corners too.
    void addFall(const WaterTriangle &triangle, const std::optional<Drop> &drop)
    {
        const auto &[a, b, c] = triangle.corners;
        const float middle = (a[1] + b[1] + c[1]) / 3;
        for (const std::array<float, 3> &corner : triangle.corners) {
            if (corner[1] == middle || (corner[1] < middle && drop))
                continue;
            const auto point = pointNear(corner);
            if (!point || (drop && std::abs(m_levels[*point] - drop->top)
                                   >= std::abs(m_levels[*point] - drop->bottom)))
                continue;
            m_inflow[*point] += corner[1] < middle ? 1.0f : -1.0f;
        }
    }

    // Lets water in where it's drawn to land in a pool. Returns the drop of each triangle's fall, but
    // only of those that it did this for.
    std::vector<std::optional<Drop>> addFeet(std::span<const WaterTriangle> water)
    {
        constexpr float FootReach = 20; // metres from the card to where the water lands
        const std::vector<std::size_t> falls = findFalls(water);
        std::vector<char> lands(water.size()); // by the number of the fall
        for (const FallFoot &foot : findFallFeet(water, m_kind.still, &m_ground)) {
            const std::array<float, 2> middle{(foot.from[0] + foot.to[0]) / 2,
                                              (foot.from[2] + foot.to[2]) / 2};
            std::optional<std::size_t> nearest;
            float least = FootReach;
            for (std::size_t i = 0; i < water.size(); ++i) {
                const float away = distanceTo(water[i], middle[0], middle[1]);
                if (water[i].type != m_kind.still + 1 || away >= least)
                    continue;
                least = away;
                nearest = falls[i];
            }
            if (!nearest)
                continue;
            const float length = std::hypot(foot.to[0] - foot.from[0], foot.to[2] - foot.from[2]);
            const int steps = std::max(int(length / m_ground.cellSize), 1);
            for (int i = 0; i <= steps; ++i) {
                const float part = float(i) / float(steps);
                // A little way out, as the foot itself may lie on the bank.
                const std::array<float, 3> place{
                        std::lerp(foot.from[0], foot.to[0], part) + foot.way[0] * 3, foot.level,
                        std::lerp(foot.from[2], foot.to[2], part) + foot.way[1] * 3};
                if (const auto point = pointNear(place)) {
                    m_inflow[*point] += 2 / float(steps + 1); // like the two ends of a card
                    lands[*nearest] = 1;
                }
            }
        }
        std::vector<Drop> drops(water.size()); // by the number of the fall too
        for (std::size_t i = 0; i < water.size(); ++i) {
            Drop &drop = drops[falls[i]];
            for (const std::array<float, 3> &corner : water[i].corners)
                drop = {std::max(drop.top, corner[1]), std::min(drop.bottom, corner[1])};
        }
        std::vector<std::optional<Drop>> result(water.size());
        for (std::size_t i = 0; i < water.size(); ++i) {
            if (lands[falls[i]])
                result[i] = drops[falls[i]];
        }
        return result;
    }

    // A river's end lies at the nearest water.
    void addEnd(const RiverEnd &end)
    {
        constexpr int Reach = 8; // points
        const auto column = std::int64_t(std::lround(end.x / m_ground.cellSize));
        const auto row = std::int64_t(std::lround(end.z / m_ground.cellSize));
        std::optional<std::size_t> nearest;
        std::int64_t least = Reach * Reach + 1;
        for (std::int64_t r = row - Reach; r <= row + Reach; ++r) {
            for (std::int64_t c = column - Reach; c <= column + Reach; ++c) {
                if (r < 0 || c < 0 || r >= std::int64_t(m_height) || c >= std::int64_t(m_width))
                    continue;
                const std::size_t i = index(std::uint32_t(c), std::uint32_t(r));
                const std::int64_t away = (c - column) * (c - column) + (r - row) * (r - row);
                if (m_levels[i] != Dry && away < least) {
                    least = away;
                    nearest = i;
                }
            }
        }
        if (nearest && end.enters)
            m_inflow[*nearest] += 1;
        else if (nearest)
            m_exits[*nearest] = 1;
    }

    // Calls back with every neighbour that is in the liquid too.
    template<typename Visit>
    void forNeighbours(std::size_t i, const Visit &visit) const
    {
        const std::size_t column = i % m_width;
        const auto offer = [&](bool exists, std::size_t other, int axis, int side) {
            if (exists && m_levels[other] != Dry)
                visit(other, axis, side);
        };
        offer(column > 0, i - 1, 0, -1);
        offer(column + 1 < m_width, i + 1, 0, 1);
        offer(i >= m_width, i - m_width, 1, -1);
        offer(i + m_width < m_levels.size(), i + m_width, 1, 1);
    }

    // Only with those that belong to the same level pool.
    template<typename Visit>
    void forPoolNeighbours(std::size_t i, const Visit &visit) const
    {
        forNeighbours(i, [&](std::size_t other, int axis, int side) {
            if (!isSteep(other))
                visit(other, axis, side);
        });
    }

    bool isSteep(std::size_t i) const { return m_downhill[i] != std::array<float, 2>{}; }

    // Some streams down a slope are marked as liquid that lies still. Returns the direction that it
    // runs in here, or zero where it's level.
    std::array<float, 2> downhillAt(std::size_t i) const
    {
        std::array<float, 2> drop{};
        std::array<int, 2> count{};
        forNeighbours(i, [&](std::size_t other, int axis, int side) {
            drop[std::size_t(axis)] += float(side) * (m_levels[i] - m_levels[other]);
            ++count[std::size_t(axis)];
        });
        for (std::size_t axis = 0; axis < 2; ++axis)
            drop[axis] /= float(std::max(count[axis], 1)) * m_ground.cellSize;
        const float slope = std::hypot(drop[0], drop[1]);
        if (slope < Steep)
            return {};
        return {drop[0] / slope, drop[1] / slope};
    }

    // Like a fall, a slope fills the pool at its foot and drains the one at its top.
    void addSlope(std::size_t i)
    {
        forPoolNeighbours(i, [&](std::size_t other, int, int) {
            m_inflow[other] += m_levels[i] > m_levels[other] ? 1.0f : -1.0f;
        });
    }

    std::vector<std::size_t> poolAround(std::size_t start, std::vector<char> &seen) const
    {
        std::vector<std::size_t> pool{start};
        seen[start] = 1;
        for (std::size_t next = 0; next < pool.size(); ++next) {
            forPoolNeighbours(pool[next], [&](std::size_t other, int, int) {
                if (!seen[other]) {
                    seen[other] = 1;
                    pool.push_back(other);
                }
            });
        }
        return pool;
    }

    // Whether water runs out of the playfield here: into the sea, or over the edge of the map.
    bool isOutlet(std::size_t i) const
    {
        const std::size_t column = i % m_width;
        const std::size_t row = i / m_width;
        return column == 0 || row == 0 || column + 1 == m_width || row + 1 == m_height
                || isSea(i - 1) || isSea(i + 1) || isSea(i - m_width) || isSea(i + m_width);
    }

    // How many points each one is from the nearest bank.
    std::vector<float> distancesFromBank(const std::vector<std::size_t> &pool) const
    {
        std::vector<float> distances(m_levels.size(), 0);
        std::vector<std::size_t> next;
        for (const std::size_t i : pool) {
            int count = 0;
            forPoolNeighbours(i, [&](std::size_t, int, int) { ++count; });
            if (count < 4) {
                distances[i] = 1;
                next.push_back(i);
            }
        }
        for (std::size_t n = 0; n < next.size(); ++n) {
            forPoolNeighbours(next[n], [&](std::size_t other, int, int) {
                if (distances[other] == 0) {
                    distances[other] = distances[next[n]] + 1;
                    next.push_back(other);
                }
            });
        }
        return distances;
    }

    // As much has to run out of a pool as into it. What the falls don't take away, or bring, goes
    // through the outlets, or sinks or wells up: evenly all over the pool, or in its widest part.
    void balance(const std::vector<std::size_t> &pool)
    {
        std::vector<float> shares(pool.size(), 1);
        if (m_kind.leaves) {
            const bool hasExits = std::ranges::any_of(
                    pool, [this](std::size_t i) { return m_exits[i] != 0; });
            for (std::size_t p = 0; p < pool.size(); ++p)
                shares[p] = (hasExits ? m_exits[pool[p]] != 0 : isOutlet(pool[p])) ? 1.0f : 0.0f;
            if (std::ranges::count(shares, 0.0f) == std::ptrdiff_t(shares.size())) {
                const std::vector<float> distances = distancesFromBank(pool);
                for (std::size_t p = 0; p < pool.size(); ++p)
                    shares[p] = distances[pool[p]] * distances[pool[p]] * distances[pool[p]];
            }
        }
        double left = 0;
        double all = 0;
        for (std::size_t p = 0; p < pool.size(); ++p) {
            left += m_inflow[pool[p]];
            all += shares[p];
        }
        for (std::size_t p = 0; p < pool.size(); ++p)
            m_inflow[pool[p]] -= float(left * shares[p] / all);
    }

    // Finds the pressure that drives as much through every point as runs into it, with conjugate
    // gradients: a long river would take a simpler method far too many rounds.
    void solve(const std::vector<std::size_t> &pool)
    {
        // All of this is by the points' order in the pool. Without a neighbour on a side, a point is
        // its own there, as nothing runs between the two.
        struct Point
        {
            std::array<std::uint32_t, 4> neighbours{};
            double pressure = 0;
            double missing = 0; // that doesn't run through it yet
            double way = 0; // that the pressure is changed in
            double through = 0;
        };
        std::vector<Point> all(pool.size());
        std::vector<std::uint32_t> order(m_levels.size());
        for (std::size_t p = 0; p < pool.size(); ++p)
            order[pool[p]] = std::uint32_t(p);
        double error = 0;
        for (std::size_t p = 0; p < pool.size(); ++p) {
            all[p].neighbours.fill(std::uint32_t(p));
            std::size_t count = 0;
            forPoolNeighbours(pool[p], [&](std::size_t other, int, int) {
                all[p].neighbours[count++] = order[other];
            });
            all[p].missing = all[p].way = m_inflow[pool[p]];
            error += all[p].missing * all[p].missing;
        }
        const double enough = error * Exact * Exact;
        const Point *points = all.data();
        for (int round = 0; round < Rounds && error > enough; ++round) {
            double along = 0;
            for (Point &point : all) {
                const auto &[a, b, c, d] = point.neighbours;
                point.through = 4 * point.way - points[a].way - points[b].way - points[c].way
                        - points[d].way;
                along += point.through * point.way;
            }
            if (along <= 0)
                break;
            const double step = error / along;
            double next = 0;
            for (Point &point : all) {
                point.pressure += step * point.way;
                point.missing -= step * point.through;
                next += point.missing * point.missing;
            }
            const double carry = next / error;
            for (Point &point : all)
                point.way = point.missing + carry * point.way;
            error = next;
        }
        for (std::size_t p = 0; p < pool.size(); ++p)
            m_pressure[pool[p]] = float(all[p].pressure);
    }

    void findSpeeds(const std::vector<std::size_t> &pool,
                    std::vector<std::array<float, 2>> &speeds) const
    {
        float fast = 0;
        float through = 0; // all that runs into the pool
        for (const std::size_t i : pool) {
            through += std::max(m_inflow[i], 0.0f);
            std::array<float, 2> &speed = speeds[i];
            forPoolNeighbours(i, [&](std::size_t other, int axis, int side) {
                speed[std::size_t(axis)] += float(side) * (m_pressure[i] - m_pressure[other]) / 2;
            });
            fast = std::max(fast, std::hypot(speed[0], speed[1]));
        }
        if (m_kind.narrow > 0)
            fast = through / m_kind.narrow;
        for (const std::size_t i : pool) {
            const float speed = std::hypot(speeds[i][0], speeds[i][1]);
            if (speed <= 0)
                continue;
            const float share = fast > 0 ? std::min(speed / fast, 1.0f) : 1.0f;
            const float wanted = m_kind.fastest * std::pow(share, m_kind.evenness);
            speeds[i] = {speeds[i][0] / speed * wanted, speeds[i][1] / speed * wanted};
        }
    }

    // Where the speed changes much over a short way, it would draw out what floats on the liquid.
    void smooth(const std::vector<std::size_t> &moving,
                std::vector<std::array<float, 2>> &speeds) const
    {
        std::vector<std::array<float, 2>> next(moving.size());
        for (int round = 0; round < SmoothRounds; ++round) {
            for (std::size_t p = 0; p < moving.size(); ++p) {
                std::array<float, 2> sum = speeds[moving[p]];
                float count = 1;
                forNeighbours(moving[p], [&](std::size_t other, int, int) {
                    sum[0] += speeds[other][0];
                    sum[1] += speeds[other][1];
                    ++count;
                });
                next[p] = {sum[0] / count, sum[1] / count};
                // Never uphill, whatever the liquid around it does.
                const auto &down = m_downhill[moving[p]];
                const float along = next[p][0] * down[0] + next[p][1] * down[1];
                const float missing = isSteep(moving[p]) ? std::max(Slowest - along, 0.0f) : 0.0f;
                next[p] = {next[p][0] + down[0] * missing, next[p][1] + down[1] * missing};
            }
            for (std::size_t p = 0; p < moving.size(); ++p)
                speeds[moving[p]] = next[p];
        }
    }

    // Lets the banks go along with the water beside them. Between a river and a bank at rest the
    // speed would sink over most of a narrow one, and bend all that floats on it.
    void spread(std::vector<std::array<float, 2>> &speeds) const
    {
        constexpr int BankPoints = 2;
        const auto moves = [&](std::size_t i) { return speeds[i] != std::array<float, 2>{}; };
        for (int round = 0; round < BankPoints; ++round) {
            std::vector<std::pair<std::size_t, std::array<float, 2>>> added;
            for (std::uint32_t row = 0; row < m_height; ++row) {
                for (std::uint32_t column = 0; column < m_width; ++column) {
                    const std::size_t i = index(column, row);
                    if (m_levels[i] != Dry || moves(i))
                        continue;
                    std::array<float, 2> sum{};
                    int count = 0;
                    const auto add = [&](bool exists, std::size_t other) {
                        if (!exists || !moves(other))
                            return;
                        sum[0] += speeds[other][0];
                        sum[1] += speeds[other][1];
                        ++count;
                    };
                    add(column > 0, i - 1);
                    add(column + 1 < m_width, i + 1);
                    add(row > 0, i - m_width);
                    add(row + 1 < m_height, i + m_width);
                    if (count > 0)
                        added.push_back({i, {sum[0] / float(count), sum[1] / float(count)}});
                }
            }
            for (const auto &[i, speed] : added)
                speeds[i] = speed;
        }
    }

    const Kind m_kind;
    const PlayfieldGround &m_ground;
    const SeaMap &m_sea;
    std::uint32_t m_width;
    std::uint32_t m_height;
    std::vector<float> m_levels; // of the liquid, Dry where there is none
    std::vector<float> m_inflow; // from falls, below zero where they take it away
    std::vector<char> m_exits; // 1 where a river's end takes away what is left
    std::vector<float> m_pressure;
    std::vector<std::array<float, 2>> m_downhill; // a direction, or zero where it's level
};

LiquidFlow findFlow(const Kind &kind, const PlayfieldGround &ground,
                    std::span<const WaterTriangle> water, const SeaMap &sea,
                    std::span<const RiverEnd> ends)
{
    const bool exists = std::ranges::any_of(water, [&](const WaterTriangle &triangle) {
        return triangle.type == kind.still;
    });
    return exists ? FlowFinder(kind, ground, water, sea, ends).find() : LiquidFlow();
}

} // namespace

LiquidFlow findLavaFlow(const PlayfieldGround &ground, std::span<const WaterTriangle> water)
{
    return findFlow(Lava, ground, water, SeaMap(), {});
}

LiquidFlow findRiverFlow(const PlayfieldGround &ground, std::span<const WaterTriangle> water,
                         const SeaMap &sea, std::span<const RiverEnd> ends)
{
    return findFlow(Water, ground, water, sea, ends);
}

} // namespace neweden

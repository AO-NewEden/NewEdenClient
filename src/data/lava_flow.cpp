// SPDX-License-Identifier: GPL-3.0-only
#include "lava_flow.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace neweden {

namespace {

constexpr float Dry = -std::numeric_limits<float>::infinity();
constexpr float Reach = 10; // metres from a fall's end to the pool it joins
constexpr float LevelReach = 2; // metres between their heights
constexpr float Steep = 0.12f; // metres that lava rises for each metre before it runs downhill
constexpr int Rounds = 500; // of solving for the pressure
constexpr float Hurry = 1.9f; // how far each round goes beyond its answer; it has to stay below 2
constexpr float Slowest = 0.5f; // metres a second, down a slope
constexpr int SmoothRounds = 14; // evens speeds out over about 10 metres
constexpr float Evenness = 0.35f; // 1 would leave all but the falls' surroundings nearly still

class FlowFinder
{
public:
    FlowFinder(const PlayfieldGround &ground, std::span<const WaterTriangle> water)
        : m_ground(ground), m_width(ground.cellsAcross + 1), m_height(ground.cellsDown + 1),
          m_levels(std::size_t(m_width) * m_height, Dry), m_inflow(m_levels.size(), 0),
          m_pressure(m_levels.size(), 0), m_downhill(m_levels.size())
    {
        for (const WaterTriangle &triangle : water) {
            if (triangle.type == StillLiquid::Lava)
                fill(triangle);
        }
        for (std::uint32_t row = 0; row < m_height; ++row) {
            for (std::uint32_t column = 0; column < m_width; ++column) {
                float &level = m_levels[index(column, row)];
                if (level <= ground.heights[std::size_t(row) * ground.gridWidth + column])
                    level = Dry;
            }
        }
        for (const WaterTriangle &triangle : water) {
            if (triangle.type == StillLiquid::Lava + 1)
                addFall(triangle);
        }
        for (std::size_t i = 0; i < m_levels.size(); ++i) {
            if (m_levels[i] != Dry)
                m_downhill[i] = downhillAt(i);
        }
        for (std::size_t i = 0; i < m_levels.size(); ++i) {
            if (isSteep(i))
                addSlope(i);
        }
    }

    LavaFlow find()
    {
        std::vector<std::array<float, 2>> speeds(m_levels.size());
        std::vector<std::size_t> moving;
        std::vector<char> seen(m_levels.size());
        for (std::size_t start = 0; start < m_levels.size(); ++start) {
            if (m_levels[start] == Dry || seen[start])
                continue;
            if (isSteep(start)) {
                speeds[start] = {m_downhill[start][0] * LavaFlow::Fastest,
                                 m_downhill[start][1] * LavaFlow::Fastest};
                moving.push_back(start);
                continue;
            }
            const std::vector<std::size_t> pool = poolAround(start, seen);
            const bool hasFall = std::ranges::any_of(
                    pool, [this](std::size_t i) { return m_inflow[i] != 0; });
            if (!hasFall)
                continue;
            solve(pool);
            findSpeeds(pool, speeds);
            moving.insert(moving.end(), pool.begin(), pool.end());
        }
        if (moving.empty())
            return {};
        smooth(moving, speeds);
        return {m_width, m_height, std::move(speeds)};
    }

private:
    std::size_t index(std::uint32_t column, std::uint32_t row) const
    {
        return std::size_t(row) * m_width + column;
    }

    // Notes the lava's height at every point the triangle covers.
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

    // The point of a pool nearest to the end of a fall, if one lies there at the same height.
    std::optional<std::size_t> pointNear(const std::array<float, 3> &end) const
    {
        const float column = end[0] / m_ground.cellSize;
        const float row = end[2] / m_ground.cellSize;
        const auto reach = std::int64_t(std::ceil(Reach / m_ground.cellSize));
        std::optional<std::size_t> nearest;
        float least = Reach / m_ground.cellSize;
        for (std::int64_t r = std::llround(row) - reach; r <= std::llround(row) + reach; ++r) {
            for (std::int64_t c = std::llround(column) - reach; c <= std::llround(column) + reach;
                 ++c) {
                if (r < 0 || c < 0 || r >= std::int64_t(m_height) || c >= std::int64_t(m_width))
                    continue;
                const std::size_t i = index(std::uint32_t(c), std::uint32_t(r));
                const float away = std::hypot(float(c) - column, float(r) - row);
                if (m_levels[i] == Dry || std::abs(m_levels[i] - end[1]) > LevelReach
                    || away >= least)
                    continue;
                least = away;
                nearest = i;
            }
        }
        return nearest;
    }

    // Lava enters a pool at a fall's low corners, and leaves one at its high corners.
    void addFall(const WaterTriangle &triangle)
    {
        const auto &[a, b, c] = triangle.corners;
        const float middle = (a[1] + b[1] + c[1]) / 3;
        for (const std::array<float, 3> &corner : triangle.corners) {
            if (corner[1] == middle)
                continue;
            if (const auto point = pointNear(corner))
                m_inflow[*point] += corner[1] < middle ? 1.0f : -1.0f;
        }
    }

    // Calls back with every neighbour that is in lava too.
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

    // Some streams down a slope are marked as lava that lies still. Returns the direction that lava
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

    // Finds the pressure that drives as much through every point as runs into it. What no fall takes
    // away, or brings, sinks or wells up evenly all over the pool.
    void solve(const std::vector<std::size_t> &pool)
    {
        float left = 0;
        for (const std::size_t i : pool)
            left += m_inflow[i];
        const float even = left / float(pool.size());
        for (int round = 0; round < Rounds; ++round) {
            for (const std::size_t i : pool) {
                float sum = 0;
                int count = 0;
                forPoolNeighbours(i, [&](std::size_t other, int, int) {
                    sum += m_pressure[other];
                    ++count;
                });
                if (count > 0)
                    m_pressure[i] += Hurry
                            * ((sum + m_inflow[i] - even) / float(count) - m_pressure[i]);
            }
        }
    }

    void findSpeeds(const std::vector<std::size_t> &pool,
                    std::vector<std::array<float, 2>> &speeds) const
    {
        float fastest = 0;
        for (const std::size_t i : pool) {
            std::array<float, 2> &speed = speeds[i];
            forPoolNeighbours(i, [&](std::size_t other, int axis, int side) {
                speed[std::size_t(axis)] += float(side) * (m_pressure[i] - m_pressure[other]) / 2;
            });
            fastest = std::max(fastest, std::hypot(speed[0], speed[1]));
        }
        for (const std::size_t i : pool) {
            const float speed = std::hypot(speeds[i][0], speeds[i][1]);
            if (speed <= 0)
                continue;
            const float wanted = LavaFlow::Fastest * std::pow(speed / fastest, Evenness);
            speeds[i] = {speeds[i][0] / speed * wanted, speeds[i][1] / speed * wanted};
        }
    }

    // Where the speed changes much over a short way, it would draw out what floats on the lava.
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
                // Never uphill, whatever the lava around it does.
                const auto &down = m_downhill[moving[p]];
                const float along = next[p][0] * down[0] + next[p][1] * down[1];
                const float missing = isSteep(moving[p]) ? std::max(Slowest - along, 0.0f) : 0.0f;
                next[p] = {next[p][0] + down[0] * missing, next[p][1] + down[1] * missing};
            }
            for (std::size_t p = 0; p < moving.size(); ++p)
                speeds[moving[p]] = next[p];
        }
    }

    const PlayfieldGround &m_ground;
    std::uint32_t m_width;
    std::uint32_t m_height;
    std::vector<float> m_levels; // of the lava, Dry where there is none
    std::vector<float> m_inflow; // from falls, below zero where they take it away
    std::vector<float> m_pressure;
    std::vector<std::array<float, 2>> m_downhill; // a direction, or zero where lava is level
};

} // namespace

LavaFlow findLavaFlow(const PlayfieldGround &ground, std::span<const WaterTriangle> water)
{
    const bool hasLava = std::ranges::any_of(water, [](const WaterTriangle &triangle) {
        return triangle.type == StillLiquid::Lava;
    });
    return hasLava ? FlowFinder(ground, water).find() : LavaFlow();
}

} // namespace neweden

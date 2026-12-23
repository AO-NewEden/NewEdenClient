// SPDX-License-Identifier: GPL-3.0-only
#include "river_grid.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace neweden {

namespace {

constexpr float None = std::numeric_limits<float>::quiet_NaN();
constexpr float Margin = 2; // of the ground's cells, around the waterways

// What a wet point of the body is: part of a lake, of a waterway's channel, or of the head of a
// waterway that nothing runs into.
enum class Kind : char { Lake, Channel, Head };

std::uint32_t nearestPoint(const PlayfieldGround &ground, float x, float z)
{
    const auto column = std::uint32_t(
            std::clamp(std::lround(x / ground.cellSize), 0l, long(ground.gridWidth) - 1));
    const auto row = std::uint32_t(
            std::clamp(std::lround(z / ground.cellSize), 0l, long(ground.gridHeight) - 1));
    return row * ground.gridWidth + column;
}

} // namespace

std::vector<RiverGrid> findRiverGrids(const RiverNetwork &network,
                                      std::span<const WaterBody> bodies,
                                      const PlayfieldGround &ground, float cellSize)
{
    std::vector<RiverGrid> grids;
    const float step = ground.cellSize;
    // The level of every body's water at the ground's points under it.
    std::vector<std::unordered_map<std::uint32_t, float>> levelsOf(bodies.size());
    for (std::size_t b = 0; b < bodies.size(); ++b) {
        for (std::size_t i = 0; i < bodies[b].points.size(); ++i)
            levelsOf[b].emplace(bodies[b].points[i], bodies[b].levels[i]);
    }
    for (std::size_t b = 0; b < bodies.size(); ++b) {
        const WaterBody &body = bodies[b];
        std::vector<const RiverPath *> reaches;
        for (const RiverPath &reach : network.reaches) {
            if (reach.body == b && !reach.points.empty())
                reaches.push_back(&reach);
        }
        if (reaches.empty())
            continue;

        std::unordered_map<std::uint32_t, std::size_t> indexOf;
        for (std::size_t i = 0; i < body.points.size(); ++i)
            indexOf.emplace(body.points[i], i);

        // The wet points between the banks of a reach are its channel; the others are lake.
        std::vector<Kind> kinds(body.points.size(), Kind::Lake);
        float lowestX = std::numeric_limits<float>::infinity(), lowestZ = lowestX;
        float highestX = -lowestX, highestZ = -lowestX;
        const auto include = [&](float x, float z) {
            lowestX = std::min(lowestX, x);
            highestX = std::max(highestX, x);
            lowestZ = std::min(lowestZ, z);
            highestZ = std::max(highestZ, z);
        };
        for (const RiverPath *reach : reaches) {
            const bool hasHead = std::ranges::none_of(network.reaches, [reach](const RiverPath &other) {
                return other.to == reach->from;
            });
            for (std::size_t k = 0; k < reach->points.size(); ++k) {
                const RiverPath::Point &point = reach->points[k];
                const float around = std::max(point.left, point.right) + 2 * step;
                const long firstColumn = std::lround(std::floor((point.x - around) / step));
                const long lastColumn = std::lround(std::ceil((point.x + around) / step));
                const long firstRow = std::lround(std::floor((point.z - around) / step));
                const long lastRow = std::lround(std::ceil((point.z + around) / step));
                for (long row = std::max(firstRow, 0l);
                     row <= std::min(lastRow, long(ground.gridHeight) - 1); ++row) {
                    for (long column = std::max(firstColumn, 0l);
                         column <= std::min(lastColumn, long(ground.gridWidth) - 1); ++column) {
                        const auto found =
                                indexOf.find(std::uint32_t(row) * ground.gridWidth
                                             + std::uint32_t(column));
                        if (found == indexOf.end())
                            continue;
                        const float dx = float(column) * step - point.x;
                        const float dz = float(row) * step - point.z;
                        const float along = dx * point.way[0] + dz * point.way[1];
                        const float across = -dx * point.way[1] + dz * point.way[0];
                        if (std::abs(along) > 0.75f * step || across > point.left + step
                            || across < -point.right - step)
                            continue;
                        Kind &kind = kinds[found->second];
                        if (k == 0 && hasHead)
                            kind = Kind::Head;
                        else if (kind == Kind::Lake)
                            kind = Kind::Channel;
                        include(float(column) * step, float(row) * step);
                    }
                }
            }
        }

        // Where the water leaves: the points of each spill that a reach ends at, with the level
        // of the water it runs into there, or none at a drop.
        std::unordered_map<std::uint32_t, float> leaves;
        for (const RiverPath *reach : reaches) {
            if (!reach->spill)
                continue;
            const float level = reach->end == RiverPath::End::Level && reach->into
                    ? bodies[*reach->into].level
                    : -std::numeric_limits<float>::infinity();
            for (const std::uint32_t point : body.spills[*reach->spill]) {
                leaves[point] = level;
                include(float(point % ground.gridWidth) * step,
                        float(point / ground.gridWidth) * step);
            }
        }
        if (lowestX > highestX)
            continue;

        RiverGrid grid;
        grid.body = b;
        grid.cellSize = cellSize;
        grid.x = std::max(lowestX - Margin * step, 0.0f);
        grid.z = std::max(lowestZ - Margin * step, 0.0f);
        const float endX = std::min(highestX + Margin * step, float(ground.gridWidth - 1) * step);
        const float endZ = std::min(highestZ + Margin * step, float(ground.gridHeight - 1) * step);
        grid.columns = std::uint32_t(std::max(std::ceil((endX - grid.x) / cellSize), 1.0f));
        grid.rows = std::uint32_t(std::max(std::ceil((endZ - grid.z) / cellSize), 1.0f));
        const std::size_t count = std::size_t(grid.columns) * grid.rows;
        grid.ground.resize(count);
        grid.levels.assign(count, None);
        grid.held.assign(count, None);
        // The highest water of the other bodies at a point of the ground; nothing where none is.
        const auto elsewhereAt = [&levelsOf, b](std::uint32_t point) {
            float level = None;
            for (std::size_t other = 0; other < levelsOf.size(); ++other) {
                const auto found = levelsOf[other].find(point);
                if (other != b && found != levelsOf[other].end()
                    && !(found->second <= level))
                    level = found->second;
            }
            return level;
        };
        for (std::uint32_t row = 0; row < grid.rows; ++row) {
            for (std::uint32_t column = 0; column < grid.columns; ++column) {
                const float x = grid.x + (float(column) + 0.5f) * cellSize;
                const float z = grid.z + (float(row) + 0.5f) * cellSize;
                const std::size_t cell = grid.index(column, row);
                const float height = groundHeightAt(ground, x, z);
                grid.ground[cell] = height;
                const std::uint32_t point = nearestPoint(ground, x, z);
                if (const auto left = leaves.find(point); left != leaves.end()) {
                    grid.held[cell] = std::max(left->second, height);
                    if (left->second > height)
                        grid.levels[cell] = left->second;
                    continue;
                }
                const auto found = indexOf.find(point);
                if (found == indexOf.end()) {
                    // Another body's water is not this grid's to run: it's kept as it is.
                    const float other = elsewhereAt(point);
                    if (other > height) {
                        grid.held[cell] = other;
                        grid.levels[cell] = other;
                    }
                    continue;
                }
                const float level = body.levels[found->second];
                if (kinds[found->second] != Kind::Channel)
                    grid.held[cell] = std::max(level, height);
                if (level > height)
                    grid.levels[cell] = level;
            }
        }
        grids.push_back(std::move(grid));
    }
    return grids;
}

ShallowWater startWater(const RiverGrid &grid)
{
    ShallowWater water(grid.columns, grid.rows, grid.cellSize, grid.ground);
    for (std::uint32_t row = 0; row < grid.rows; ++row) {
        for (std::uint32_t column = 0; column < grid.columns; ++column) {
            const std::size_t cell = grid.index(column, row);
            if (!std::isnan(grid.held[cell]))
                water.hold(column, row, grid.held[cell]);
            else if (!std::isnan(grid.levels[cell]))
                water.fill(column, row, grid.levels[cell]);
        }
    }
    return water;
}

} // namespace neweden

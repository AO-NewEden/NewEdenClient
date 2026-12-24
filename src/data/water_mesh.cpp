// SPDX-License-Identifier: GPL-3.0-only
#include "water_mesh.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace neweden {

namespace {

constexpr int IntoBank = 2; // cells of a river's grid that its surface goes on past the last wet one
constexpr float SameLevel = 0.5f; // metres within which a lake's water joins a river's
constexpr float BesideCut = 8; // metres to each side of a cut that the river's surface ends there too
constexpr float OnLine = 1e-3f; // metres
constexpr float Finest = 1024; // vertices nearer than one part in this of a metre are the same

using Corner = WaterMesh::Vertex;
using Polygon = std::vector<Corner>;

Corner between(const Corner &a, const Corner &b, float share)
{
    // From the same end whichever way round the two come, so that both sides of an edge get the
    // same corner.
    if (std::tie(b.x, b.z) < std::tie(a.x, a.z))
        return between(b, a, 1 - share);
    Corner corner = a.grid >= 0 ? a : b;
    corner.x = std::lerp(a.x, b.x, share);
    corner.z = std::lerp(a.z, b.z, share);
    corner.level = std::lerp(a.level, b.level, share);
    return corner;
}

float alongOf(const WaterCut &cut, const Corner &corner)
{
    return cut.way[0] * corner.x + cut.way[1] * corner.z;
}

float acrossOf(const WaterCut &cut, const Corner &corner)
{
    return -cut.way[1] * corner.x + cut.way[0] * corner.z;
}

Corner middleOf(const Polygon &polygon)
{
    Corner middle = polygon.front();
    middle.x = middle.z = middle.level = 0;
    for (const Corner &corner : polygon) {
        middle.x += corner.x / float(polygon.size());
        middle.z += corner.z / float(polygon.size());
        middle.level += corner.level / float(polygon.size());
        if (corner.grid < 0)
            middle.grid = -1; // beside a river, but not on its grid
    }
    return middle;
}

// The part of the polygon that lies before the cut, if it's water that the cut ends.
Polygon before(const WaterCut &cut, const Polygon &polygon)
{
    const Corner middle = middleOf(polygon);
    const float across = acrossOf(cut, middle);
    if (cut.columns.empty() || middle.level < cut.above || alongOf(cut, middle) > cut.end
        || across < cut.columns.front() - BesideCut || across > cut.columns.back() + BesideCut)
        return polygon;
    Polygon kept;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const Corner &a = polygon[i];
        const Corner &b = polygon[(i + 1) % polygon.size()];
        const float ofA = cut.along - alongOf(cut, a);
        const float ofB = cut.along - alongOf(cut, b);
        if (ofA >= -OnLine)
            kept.push_back(a);
        if ((ofA > OnLine && ofB < -OnLine) || (ofA < -OnLine && ofB > OnLine))
            kept.push_back(between(a, b, ofA / (ofA - ofB)));
    }
    // What only touches the line has nothing before it.
    const bool isBefore = std::ranges::any_of(kept, [&cut](const Corner &corner) {
        return cut.along - alongOf(cut, corner) > OnLine;
    });
    return isBefore ? kept : Polygon();
}

bool isOnLine(const WaterCut &cut, const Corner &corner)
{
    return std::abs(cut.along - alongOf(cut, corner)) <= OnLine;
}

float levelOf(const RiverGrid &grid, std::size_t cell)
{
    return std::isnan(grid.held[cell]) ? grid.levels[cell] : grid.held[cell];
}

bool isWet(const RiverGrid &grid, std::size_t cell)
{
    return levelOf(grid, cell) > grid.ground[cell]; // not if it's no number
}

class Builder
{
public:
    Builder(std::span<const WaterBody> bodies, const PlayfieldGround &ground,
            std::span<const RiverGrid> grids, const SeaMap &sea)
        : m_bodies(bodies), m_ground(ground), m_grids(grids), m_sea(sea),
          m_levels(bodies.size()), m_across(ground.gridWidth - 1), m_down(ground.gridHeight - 1),
          m_gridOf(std::size_t(m_across) * m_down, -1)
    {
        for (std::size_t b = 0; b < bodies.size(); ++b) {
            for (std::size_t i = 0; i < bodies[b].points.size(); ++i)
                m_levels[b].emplace(bodies[b].points[i], bodies[b].levels[i]);
        }
        claimCells();
    }

    std::vector<Polygon> polygons() const
    {
        std::vector<Polygon> found;
        for (std::size_t g = 0; g < m_grids.size(); ++g)
            addRiver(g, found);
        addLakes(found);
        return found;
    }

private:
    std::size_t cellAt(std::int64_t column, std::int64_t row) const
    {
        return std::size_t(row) * m_across + std::size_t(column);
    }

    bool isInside(std::int64_t column, std::int64_t row) const
    {
        return column >= 0 && row >= 0 && column < m_across && row < m_down;
    }

    // Which grid draws each cell of the ground: the one whose own body is there, if several reach it.
    void claimCells()
    {
        std::vector<char> isOwn(m_gridOf.size(), 0);
        for (std::size_t g = 0; g < m_grids.size(); ++g) {
            const RiverGrid &grid = m_grids[g];
            const float size = m_ground.cellSize;
            const auto firstColumn = std::int64_t(std::lround(grid.x / size));
            const auto firstRow = std::int64_t(std::lround(grid.z / size));
            const auto columns = std::int64_t(std::lround(float(grid.columns) * grid.cellSize / size));
            const auto rows = std::int64_t(std::lround(float(grid.rows) * grid.cellSize / size));
            for (std::int64_t row = firstRow; row < firstRow + rows; ++row) {
                for (std::int64_t column = firstColumn; column < firstColumn + columns; ++column) {
                    if (!isInside(column, row))
                        continue;
                    const std::size_t cell = cellAt(column, row);
                    const bool own = m_levels[grid.body].contains(
                            std::uint32_t(row) * m_ground.gridWidth + std::uint32_t(column));
                    if (m_gridOf[cell] < 0 || (own && !isOwn[cell])) {
                        m_gridOf[cell] = std::int32_t(g);
                        isOwn[cell] = own;
                    }
                }
            }
        }
    }

    // Whether the sea alone is drawn there.
    bool isSea(std::uint32_t type, float x, float z) const
    {
        if (m_sea.points.empty() || type != StillLiquid::Plain)
            return false;
        const auto column = std::clamp(std::lround(x / m_sea.cellSize), 0l, long(m_sea.width) - 1);
        const auto row = std::clamp(std::lround(z / m_sea.cellSize), 0l, long(m_sea.height) - 1);
        return m_sea.points[std::size_t(row) * m_sea.width + std::size_t(column)].distance > 0;
    }

    bool isAllSea(const Polygon &polygon) const
    {
        return std::ranges::all_of(polygon, [this](const Corner &corner) {
            return isSea(corner.type, corner.x, corner.z);
        });
    }

    // The liquid's type at a cell of a grid: that of the highest body there, or the grid's own.
    std::uint32_t typeAt(const RiverGrid &grid, float x, float z) const
    {
        const auto column = std::uint32_t(std::clamp(std::lround(x / m_ground.cellSize), 0l,
                                                     long(m_ground.gridWidth) - 1));
        const auto row = std::uint32_t(std::clamp(std::lround(z / m_ground.cellSize), 0l,
                                                  long(m_ground.gridHeight) - 1));
        const std::uint32_t point = row * m_ground.gridWidth + column;
        std::size_t found = grid.body;
        if (!m_levels[found].contains(point)) {
            std::optional<float> highest;
            for (std::size_t b = 0; b < m_bodies.size(); ++b) {
                const auto level = m_levels[b].find(point);
                if (level != m_levels[b].end() && (!highest || level->second > *highest)) {
                    highest = level->second;
                    found = b;
                }
            }
        }
        return m_bodies[found].type;
    }

    void addRiver(std::size_t g, std::vector<Polygon> &found) const
    {
        const RiverGrid &grid = m_grids[g];
        const auto columns = std::int64_t(grid.columns);
        const auto rows = std::int64_t(grid.rows);
        // Of the cells around a corner of the grid that have water, the average level: of the four at
        // it, or else of those within a cell of the ground.
        const auto reach = std::int64_t(std::lround(m_ground.cellSize / grid.cellSize));
        const auto cornerLevel = [&](std::int64_t column, std::int64_t row) {
            float lowest = std::numeric_limits<float>::infinity();
            for (const std::int64_t around : {std::int64_t(1), std::max<std::int64_t>(reach, IntoBank)}) {
                float sum = 0;
                int count = 0;
                for (std::int64_t r = std::max<std::int64_t>(row - around, 0);
                     r <= std::min(row + around, rows) - 1; ++r) {
                    for (std::int64_t c = std::max<std::int64_t>(column - around, 0);
                         c <= std::min(column + around, columns) - 1; ++c) {
                        const std::size_t cell = grid.index(std::uint32_t(c), std::uint32_t(r));
                        lowest = std::min(lowest, grid.ground[cell]);
                        if (isWet(grid, cell)) {
                            sum += levelOf(grid, cell);
                            ++count;
                        }
                    }
                }
                if (count > 0)
                    return sum / float(count);
            }
            return lowest;
        };
        for (std::int64_t row = 0; row < rows; ++row) {
            for (std::int64_t column = 0; column < columns; ++column) {
                const std::size_t cell = grid.index(std::uint32_t(column), std::uint32_t(row));
                const float x = grid.x + (float(column) + 0.5f) * grid.cellSize;
                const float z = grid.z + (float(row) + 0.5f) * grid.cellSize;
                const auto under = std::pair(std::int64_t(x / m_ground.cellSize),
                                             std::int64_t(z / m_ground.cellSize));
                if (!isInside(under.first, under.second)
                    || m_gridOf[cellAt(under.first, under.second)] != std::int32_t(g))
                    continue;
                if (!std::isnan(grid.held[cell]) && grid.held[cell] <= grid.ground[cell])
                    continue; // where the water leaves over a drop
                bool isNear = false;
                for (std::int64_t r = std::max<std::int64_t>(row - IntoBank, 0);
                     r <= std::min(row + IntoBank, rows - 1) && !isNear; ++r) {
                    for (std::int64_t c = std::max<std::int64_t>(column - IntoBank, 0);
                         c <= std::min(column + IntoBank, columns - 1) && !isNear; ++c)
                        isNear = isWet(grid, grid.index(std::uint32_t(c), std::uint32_t(r)));
                }
                if (!isNear)
                    continue;
                const std::uint32_t type = typeAt(grid, x, z);
                Polygon square;
                for (const auto &[c, r] : {std::pair(column, row), std::pair(column + 1, row),
                                           std::pair(column + 1, row + 1), std::pair(column, row + 1)})
                    square.push_back({grid.x + float(c) * grid.cellSize,
                                      grid.z + float(r) * grid.cellSize, cornerLevel(c, r), type,
                                      std::int32_t(g)});
                if (!isAllSea(square))
                    found.push_back(std::move(square));
            }
        }
    }

    // The body's level at a point of the ground, or that of its water beside it.
    float levelBeside(std::size_t body, std::int64_t column, std::int64_t row) const
    {
        const auto at = [&](std::int64_t c, std::int64_t r) -> std::optional<float> {
            if (c < 0 || r < 0 || c >= m_ground.gridWidth || r >= m_ground.gridHeight)
                return std::nullopt;
            const auto level = m_levels[body].find(std::uint32_t(r) * m_ground.gridWidth
                                                   + std::uint32_t(c));
            return level == m_levels[body].end() ? std::nullopt : std::optional(level->second);
        };
        if (const auto own = at(column, row))
            return *own;
        float sum = 0;
        int count = 0;
        for (std::int64_t r = row - 1; r <= row + 1; ++r) {
            for (std::int64_t c = column - 1; c <= column + 1; ++c) {
                if (const auto level = at(c, r)) {
                    sum += *level;
                    ++count;
                }
            }
        }
        return count > 0 ? sum / float(count) : m_bodies[body].level;
    }

    // The grid that draws a cell of the ground and has finer or as fine cells; -1 for none.
    std::int32_t gridOver(std::int64_t column, std::int64_t row) const
    {
        return isInside(column, row) ? m_gridOf[cellAt(column, row)] : -1;
    }

    void addLakes(std::vector<Polygon> &found) const
    {
        const float size = m_ground.cellSize;
        // The highest body that is wet at a corner of each cell that no river's grid draws.
        std::map<std::size_t, std::pair<float, std::size_t>> bodyOf;
        for (std::size_t b = 0; b < m_bodies.size(); ++b) {
            std::unordered_map<std::uint32_t, char> leaves;
            for (const auto &spill : m_bodies[b].spills) {
                for (const std::uint32_t point : spill)
                    leaves.emplace(point, 1);
            }
            for (const auto &[point, level] : m_levels[b]) {
                const std::int64_t column = point % m_ground.gridWidth;
                const std::int64_t row = point / m_ground.gridWidth;
                for (const auto &[c, r] : {std::pair(column - 1, row - 1), std::pair(column, row - 1),
                                           std::pair(column - 1, row), std::pair(column, row)}) {
                    if (!isInside(c, r) || gridOver(c, r) >= 0)
                        continue;
                    const std::uint32_t first = std::uint32_t(r) * m_ground.gridWidth + std::uint32_t(c);
                    if (leaves.contains(first) || leaves.contains(first + 1)
                        || leaves.contains(first + m_ground.gridWidth)
                        || leaves.contains(first + m_ground.gridWidth + 1))
                        continue; // it runs out there
                    const auto [known, isNew] = bodyOf.try_emplace(cellAt(c, r), level, b);
                    if (!isNew && level > known->second.first)
                        known->second = {level, b};
                }
            }
        }
        for (const auto &[cell, highest] : bodyOf) {
            const std::int64_t column = std::int64_t(cell % m_across);
            const std::int64_t row = std::int64_t(cell / m_across);
            const std::size_t body = highest.second;
            const std::uint32_t type = m_bodies[body].type;
            // A corner that a river's grid also has is that river's: one vertex for both.
            const auto cornerAt = [&](std::int64_t c, std::int64_t r) {
                Corner corner{float(c) * size, float(r) * size, levelBeside(body, c, r), type, -1};
                for (const auto &[dc, dr] : {std::pair(-1, -1), std::pair(0, -1), std::pair(-1, 0),
                                             std::pair(0, 0)}) {
                    const std::int32_t grid = gridOver(c + dc, r + dr);
                    if (grid >= 0 && joins(std::size_t(grid), corner)) {
                        corner.grid = grid;
                        break;
                    }
                }
                return corner;
            };
            const std::array<std::pair<std::int64_t, std::int64_t>, 4> corners{
                    {{column, row}, {column + 1, row}, {column + 1, row + 1}, {column, row + 1}}};
            const std::array<std::pair<std::int64_t, std::int64_t>, 4> beside{
                    {{column, row - 1}, {column + 1, row}, {column, row + 1}, {column - 1, row}}};
            Polygon polygon;
            for (std::size_t side = 0; side < 4; ++side) {
                const Corner from = cornerAt(corners[side].first, corners[side].second);
                polygon.push_back(from);
                const std::int32_t over = gridOver(beside[side].first, beside[side].second);
                const Corner to = cornerAt(corners[(side + 1) % 4].first,
                                           corners[(side + 1) % 4].second);
                if (over < 0 || from.grid != over || to.grid != over)
                    continue;
                // Along a river's grid, a corner at each of its cells' corners too.
                const int steps = int(std::lround(size / m_grids[std::size_t(over)].cellSize));
                for (int i = 1; i < steps; ++i) {
                    const float share = float(i) / float(steps);
                    Corner corner = from;
                    corner.x = std::lerp(from.x, to.x, share);
                    corner.z = std::lerp(from.z, to.z, share);
                    corner.level = std::lerp(from.level, to.level, share);
                    polygon.push_back(corner);
                }
            }
            if (!isAllSea(polygon))
                found.push_back(std::move(polygon));
        }
    }

    // Whether the river's grid has water of about the corner's level within a cell of the ground.
    bool joins(std::size_t g, const Corner &corner) const
    {
        const RiverGrid &grid = m_grids[g];
        const auto column = std::int64_t(std::lround((corner.x - grid.x) / grid.cellSize));
        const auto row = std::int64_t(std::lround((corner.z - grid.z) / grid.cellSize));
        const auto reach = std::int64_t(std::lround(m_ground.cellSize / grid.cellSize));
        for (std::int64_t r = row - reach; r < row + reach; ++r) {
            for (std::int64_t c = column - reach; c < column + reach; ++c) {
                if (c < 0 || r < 0 || c >= grid.columns || r >= grid.rows)
                    continue;
                const std::size_t cell = grid.index(std::uint32_t(c), std::uint32_t(r));
                if (isWet(grid, cell) && std::abs(levelOf(grid, cell) - corner.level) < SameLevel)
                    return true;
            }
        }
        return false;
    }

    std::span<const WaterBody> m_bodies;
    const PlayfieldGround &m_ground;
    std::span<const RiverGrid> m_grids;
    const SeaMap &m_sea;
    std::vector<std::unordered_map<std::uint32_t, float>> m_levels; // of each body, by point
    std::uint32_t m_across; // cells of the ground
    std::uint32_t m_down;
    std::vector<std::int32_t> m_gridOf; // which grid draws each of them; -1 for none
};

} // namespace

WaterMesh buildWaterMesh(std::span<const WaterBody> bodies, const PlayfieldGround &ground,
                         std::span<const RiverGrid> grids, const SeaMap &sea,
                         std::span<WaterCut> cuts)
{
    WaterMesh mesh;
    if (ground.gridWidth < 2 || ground.gridHeight < 2)
        return mesh;
    std::vector<Polygon> polygons = Builder(bodies, ground, grids, sea).polygons();
    for (WaterCut &cut : cuts) {
        std::vector<float> crossings;
        for (Polygon &polygon : polygons) {
            polygon = before(cut, polygon);
            if (polygon.empty() || middleOf(polygon).level < cut.above)
                continue;
            for (const Corner &corner : polygon) {
                if (isOnLine(cut, corner))
                    crossings.push_back(acrossOf(cut, corner));
            }
        }
        std::erase_if(polygons, [](const Polygon &polygon) { return polygon.size() < 3; });
        if (cut.columns.empty())
            continue;
        const float first = cut.columns.front(), last = cut.columns.back();
        std::erase_if(crossings, [first, last](float across) {
            return across < first || across > last;
        });
        cut.columns.insert(cut.columns.end(), crossings.begin(), crossings.end());
        std::ranges::sort(cut.columns);
        // Of those that are all but the same, the first.
        const auto [from, to] = std::ranges::unique(
                cut.columns, [](float a, float b) { return b - a <= OnLine; });
        cut.columns.erase(from, to);
        for (Polygon &polygon : polygons) {
            Polygon joined;
            for (std::size_t i = 0; i < polygon.size(); ++i) {
                const Corner &a = polygon[i];
                const Corner &b = polygon[(i + 1) % polygon.size()];
                joined.push_back(a);
                if (!isOnLine(cut, a) || !isOnLine(cut, b) || middleOf(polygon).level < cut.above)
                    continue;
                const float fromA = acrossOf(cut, a), toB = acrossOf(cut, b);
                std::vector<float> inside;
                for (const float column : cut.columns) {
                    if (column > std::min(fromA, toB) + OnLine && column < std::max(fromA, toB) - OnLine)
                        inside.push_back(column);
                }
                if (toB < fromA)
                    std::ranges::reverse(inside);
                for (const float column : inside)
                    joined.push_back(between(a, b, (column - fromA) / (toB - fromA)));
            }
            polygon = std::move(joined);
        }
    }

    // Corners at the same place on the same water are one vertex.
    std::map<std::tuple<std::int32_t, std::uint32_t, long, long, long>, std::uint32_t> known;
    const auto vertex = [&](const Corner &corner) {
        const long level = corner.grid < 0 ? std::lround(corner.level * 100) : 0;
        const auto [entry, isNew] = known.try_emplace(
                std::tuple(corner.grid, corner.type, std::lround(corner.x * Finest),
                           std::lround(corner.z * Finest), level),
                std::uint32_t(mesh.vertices.size()));
        if (isNew)
            mesh.vertices.push_back(corner);
        return entry->second;
    };
    for (const Polygon &polygon : polygons) {
        std::vector<std::uint32_t> corners;
        for (const Corner &corner : polygon) {
            const std::uint32_t index = vertex(corner);
            if (corners.empty() || (corners.back() != index && corners.front() != index))
                corners.push_back(index);
        }
        if (corners.size() < 3)
            continue;
        if (corners.size() == 4 && polygon.size() == 4) {
            for (const std::size_t i : {0u, 2u, 1u, 0u, 3u, 2u})
                mesh.indices.push_back(corners[i]);
            continue;
        }
        // Around its middle: some of its corners lie on one line.
        const std::uint32_t middle = vertex(middleOf(polygon));
        for (std::size_t i = 0; i < corners.size(); ++i) {
            for (const std::uint32_t index : {middle, corners[(i + 1) % corners.size()], corners[i]})
                mesh.indices.push_back(index);
        }
    }
    return mesh;
}

std::vector<WaterTriangle> trianglesOf(const WaterMesh &mesh)
{
    std::vector<WaterTriangle> triangles;
    triangles.reserve(mesh.indices.size() / 3);
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        WaterTriangle &triangle = triangles.emplace_back();
        triangle.type = mesh.vertices[mesh.indices[i]].type;
        for (std::size_t k = 0; k < 3; ++k) {
            const WaterMesh::Vertex &vertex = mesh.vertices[mesh.indices[i + k]];
            triangle.corners[k] = {vertex.x, vertex.level, vertex.z};
        }
    }
    return triangles;
}

} // namespace neweden

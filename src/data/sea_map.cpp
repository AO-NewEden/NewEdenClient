// SPDX-License-Identifier: GPL-3.0-only
#include "sea_map.h"

#include "model.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace neweden {

namespace {

constexpr std::uint32_t StillWater = 0;
constexpr float SmallestSea = 100; // metres from the middle of the widest place to the shore
constexpr float EdgeMargin = 40; // metres
constexpr float StepWidth = 80; // metres
constexpr float OpenSea = 10000; // the distance to a shore that doesn't exist
constexpr float Infinity = std::numeric_limits<float>::infinity();
constexpr float Dry = -Infinity;
constexpr std::uint32_t None = 0xffffffff;
// A static's waterline rises this many cells for each cell inland: a wall that waves hit.
constexpr float StaticWall = 1.5f;
constexpr std::int64_t MostSteps = 4096; // cells along one triangle's waterline

class SeaFinder
{
public:
    SeaFinder(const PlayfieldGround &ground, std::span<const WaterTriangle> water,
              std::span<const PlacedModel> statics)
        : m_ground(ground), m_width(ground.cellsAcross + 1), m_height(ground.cellsDown + 1),
          m_levels(std::size_t(m_width) * m_height, Dry),
          m_staticTops(m_levels.size(), Dry), m_statics(statics)
    {
        for (const WaterTriangle &triangle : water) {
            if (triangle.type == StillWater)
                fill(triangle);
        }
        reachEdges();
        for (const PlacedModel &placed : statics)
            addStatic(placed);
    }

    // Lowers the room above the sea under every static surface that lies above it.
    void findRoom(SeaMap &map) const
    {
        map.roomWidth = std::uint32_t(float(m_width - 1) * m_ground.cellSize / SeaMap::RoomCell) + 1;
        map.roomHeight =
                std::uint32_t(float(m_height - 1) * m_ground.cellSize / SeaMap::RoomCell) + 1;
        map.room.assign(std::size_t(map.roomWidth) * map.roomHeight, SeaMap::MostRise);
        for (const PlacedModel &placed : m_statics) {
            if (!placed.model)
                continue;
            const auto [low, high] = bounds(placed);
            const std::size_t middle =
                    nearestPoint((low[0] + high[0]) / 2, (low[2] + high[2]) / 2);
            if (middle == None || m_levels[middle] == Dry)
                continue;
            const float level = m_levels[middle];
            if (high[1] < level || low[1] > level + SeaMap::MostRise)
                continue;
            for (const Model::Part &part : placed.model->parts) {
                for (std::size_t i = 0; i + 2 < part.corners.size(); i += 3) {
                    std::array<std::array<float, 3>, 3> corners;
                    for (std::size_t k = 0; k < 3; ++k)
                        corners[k] = placed.placement.apply(
                                part.vertices[part.corners[i + k]].position);
                    lowerRoom(map, corners, level);
                }
            }
        }
    }

    // Under the triangle, the water may rise no higher than the triangle where it lies above the
    // calm sea. Where it lies below, it's under water, and its waterline is a shore instead.
    static void lowerRoom(SeaMap &map, const std::array<std::array<float, 3>, 3> &corners,
                          float level)
    {
        const auto &[a, b, c] = corners;
        if (std::max({a[1], b[1], c[1]}) < level
            || std::min({a[1], b[1], c[1]}) > level + SeaMap::MostRise)
            return;
        const double area = (double(b[0]) - a[0]) * (double(c[2]) - a[2])
                - (double(c[0]) - a[0]) * (double(b[2]) - a[2]);
        if (area == 0)
            return;
        const auto range = [&](std::size_t axis, std::uint32_t count) {
            const auto [lowest, highest] = std::minmax({a[axis], b[axis], c[axis]});
            const float last = float(count - 1);
            return std::pair(
                    std::uint32_t(std::clamp(std::ceil(lowest / SeaMap::RoomCell), 0.f, last)),
                    std::uint32_t(std::clamp(std::floor(highest / SeaMap::RoomCell), 0.f, last)));
        };
        const auto [left, right] = range(0, map.roomWidth);
        const auto [top, bottom] = range(2, map.roomHeight);
        for (std::uint32_t row = top; row <= bottom; ++row) {
            for (std::uint32_t column = left; column <= right; ++column) {
                const double x = double(column) * SeaMap::RoomCell - a[0];
                const double z = double(row) * SeaMap::RoomCell - a[2];
                const double toB = (x * (double(c[2]) - a[2]) - z * (double(c[0]) - a[0])) / area;
                const double toC = (z * (double(b[0]) - a[0]) - x * (double(b[2]) - a[2])) / area;
                if (toB < 0 || toC < 0 || toB + toC > 1)
                    continue;
                const double height =
                        a[1] + toB * (double(b[1]) - a[1]) + toC * (double(c[1]) - a[1]);
                const auto rise = float(height - level);
                float &room = map.room[std::size_t(row) * map.roomWidth + column];
                if (rise >= 0)
                    room = std::min(room, rise);
            }
        }
    }

    SeaMap find() const
    {
        std::vector<char> wet(m_levels.size());
        for (std::uint32_t row = 0; row < m_height; ++row) {
            for (std::uint32_t column = 0; column < m_width; ++column)
                wet[index(column, row)] = m_levels[index(column, row)] > groundAt(column, row);
        }

        // Every shore has to be known to tell how wide the water is. Then only the sea's count.
        const std::vector<char> sea = keepSea(wet, findShores(wet));
        if (std::ranges::find(sea, 1) == sea.end())
            return {};

        SeaMap map;
        map.width = m_width;
        map.height = m_height;
        map.shores = findShores(sea);
        map.points.resize(sea.size());
        const std::vector<std::uint32_t> nearest = nearestShores(map.shores);
        const std::vector<float> levels = smoothLevels(sea);
        for (std::uint32_t row = 0; row < m_height; ++row) {
            for (std::uint32_t column = 0; column < m_width; ++column) {
                const std::size_t i = index(column, row);
                if (wet[i] && !sea[i])
                    continue;
                const bool hasShore = nearest[i] != None;
                const SeaMap::Shore shore = hasShore ? map.shores[nearest[i]] : SeaMap::Shore();
                const float distance = hasShore ? std::sqrt(square(shore, column, row)) : OpenSea;
                SeaMap::Point &point = map.points[i];
                point.level = sea[i] ? levels[i] : shore.level;
                point.distance = sea[i] ? distance : -distance;
                point.steepness = shore.steepness;
                // The real ground: the shaders draw the wet sand on it, never on a static.
                point.depth = point.level - bareGroundAt(column, row);
            }
        }
        for (int i = 0; i < 3; ++i)
            smoothSteepness(map);
        findRoom(map);
        return map;
    }

private:
    std::size_t index(std::uint32_t column, std::uint32_t row) const
    {
        return std::size_t(row) * m_width + column;
    }

    float bareGroundAt(std::uint32_t column, std::uint32_t row) const
    {
        return m_ground.heights[std::size_t(row) * m_ground.gridWidth + column];
    }

    // Or the top of a static that stands there.
    float groundAt(std::uint32_t column, std::uint32_t row) const
    {
        return std::max(bareGroundAt(column, row), m_staticTops[index(column, row)]);
    }

    // Raises the points along a static's waterline, so that it becomes a steep shore. Its inside
    // is cut off from the open sea, so it gets no sea.
    void addStatic(const PlacedModel &placed)
    {
        if (!placed.model)
            return;
        const auto [low, high] = bounds(placed);
        const std::size_t middle = nearestPoint((low[0] + high[0]) / 2, (low[2] + high[2]) / 2);
        if (middle == None)
            return;
        const float level = m_levels[middle];
        if (level == Dry || low[1] > level || high[1] < level)
            return;

        const float top = level + StaticWall * m_ground.cellSize;
        for (const Model::Part &part : placed.model->parts) {
            for (std::size_t i = 0; i + 2 < part.corners.size(); i += 3) {
                std::array<std::array<float, 3>, 3> corners;
                for (std::size_t k = 0; k < 3; ++k)
                    corners[k] = placed.placement.apply(
                            part.vertices[part.corners[i + k]].position);
                const std::vector<std::array<float, 2>> line = waterline(corners, level);
                for (std::size_t k = 0; k < line.size(); ++k)
                    raiseAlong(line[k], line[(k + 1) % line.size()], top);
            }
        }
    }

    // The lowest and highest corner of the box around the placed model.
    static std::pair<std::array<float, 3>, std::array<float, 3>> bounds(const PlacedModel &placed)
    {
        std::array<float, 3> low{Infinity, Infinity, Infinity};
        std::array<float, 3> high{-Infinity, -Infinity, -Infinity};
        for (const Model::Part &part : placed.model->parts) {
            for (const Model::Vertex &vertex : part.vertices) {
                const std::array<float, 3> point = placed.placement.apply(vertex.position);
                for (std::size_t axis = 0; axis < 3; ++axis) {
                    low[axis] = std::min(low[axis], point[axis]);
                    high[axis] = std::max(high[axis], point[axis]);
                }
            }
        }
        return {low, high};
    }

    // Where the triangle meets the level, across the map: none, one or two places, or three if it
    // lies on the level.
    static std::vector<std::array<float, 2>> waterline(
            const std::array<std::array<float, 3>, 3> &corners, float level)
    {
        std::vector<std::array<float, 2>> places;
        for (std::size_t k = 0; k < 3; ++k) {
            const std::array<float, 3> &a = corners[k];
            const std::array<float, 3> &b = corners[(k + 1) % 3];
            const float above = a[1] - level;
            const float bAbove = b[1] - level;
            if (above == 0)
                places.push_back({a[0], a[2]});
            else if ((above < 0) != (bAbove < 0) && bAbove != 0)
                places.push_back({std::lerp(a[0], b[0], above / (above - bAbove)),
                                  std::lerp(a[2], b[2], above / (above - bAbove))});
        }
        return places;
    }

    std::size_t nearestPoint(float x, float z) const
    {
        const float column = std::round(x / m_ground.cellSize);
        const float row = std::round(z / m_ground.cellSize);
        if (column < 0 || row < 0 || column >= float(m_width) || row >= float(m_height))
            return None;
        return index(std::uint32_t(column), std::uint32_t(row));
    }

    // Raises every point on the way from one place to the other, stepping only along the rows and
    // columns, so that water can't slip through between two raised points.
    void raiseAlong(std::array<float, 2> from, std::array<float, 2> to, float top)
    {
        auto column = std::int64_t(std::round(from[0] / m_ground.cellSize));
        auto row = std::int64_t(std::round(from[1] / m_ground.cellSize));
        const auto lastColumn = std::int64_t(std::round(to[0] / m_ground.cellSize));
        const auto lastRow = std::int64_t(std::round(to[1] / m_ground.cellSize));
        const std::int64_t across = std::abs(lastColumn - column);
        const std::int64_t down = std::abs(lastRow - row);
        if (across + down > MostSteps)
            return; // a damaged model, not a shape in the water
        const std::int64_t columnStep = lastColumn > column ? 1 : -1;
        const std::int64_t rowStep = lastRow > row ? 1 : -1;
        // Of the next step along a row and the next down a column, take the one whose middle comes
        // first on the way.
        std::int64_t columnsDone = 0;
        std::int64_t rowsDone = 0;
        while (true) {
            if (column >= 0 && row >= 0 && column < m_width && row < m_height) {
                float &raised = m_staticTops[index(std::uint32_t(column), std::uint32_t(row))];
                raised = std::max(raised, top);
            }
            if (columnsDone == across && rowsDone == down)
                break;
            if (rowsDone == down
                || (columnsDone < across
                    && (2 * columnsDone + 1) * down < (2 * rowsDone + 1) * across)) {
                column += columnStep;
                ++columnsDone;
            } else {
                row += rowStep;
                ++rowsDone;
            }
        }
    }

    // The square of the distance.
    float square(const SeaMap::Shore &shore, std::uint32_t column, std::uint32_t row) const
    {
        const float x = shore.x - float(column) * m_ground.cellSize;
        const float z = shore.z - float(row) * m_ground.cellSize;
        return x * x + z * z;
    }

    // Notes the water's height at every point the triangle covers.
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
                const double level = a[1] + toB * (double(b[1]) - a[1]) + toC * (double(c[1]) - a[1]);
                m_levels[index(column, row)] = std::max(m_levels[index(column, row)], float(level));
            }
        }
    }

    // The sea's panels often end a few metres before the edge of the playfield. Continue them.
    void reachEdges()
    {
        const auto continueFrom = [&](std::size_t from, std::size_t to) {
            if (m_levels[to] == Dry)
                m_levels[to] = m_levels[from];
        };
        const auto margin = std::uint32_t(EdgeMargin / m_ground.cellSize);
        for (std::uint32_t i = std::min(margin, m_width - 1); i > 0; --i) {
            for (std::uint32_t row = 0; row < m_height; ++row) {
                continueFrom(index(i, row), index(i - 1, row));
                continueFrom(index(m_width - 1 - i, row), index(m_width - i, row));
            }
        }
        for (std::uint32_t i = std::min(margin, m_height - 1); i > 0; --i) {
            for (std::uint32_t column = 0; column < m_width; ++column) {
                continueFrom(index(column, i), index(column, i - 1));
                continueFrom(index(column, m_height - 1 - i), index(column, m_height - i));
            }
        }
    }

    // The sea's panels can lie metres above or below each other. Turns such steps into slopes.
    std::vector<float> smoothLevels(const std::vector<char> &sea) const
    {
        std::vector<float> levels = m_levels;
        const auto radius = std::size_t(StepWidth / 2 / m_ground.cellSize);
        std::vector<double> sums; // of the levels before each point in the line, and their number
        std::vector<std::size_t> counts;
        const auto smoothLine = [&](std::size_t first, std::size_t step, std::size_t length) {
            sums.assign(length + 1, 0);
            counts.assign(length + 1, 0);
            for (std::size_t i = 0; i < length; ++i) {
                const std::size_t at = first + i * step;
                sums[i + 1] = sums[i] + (sea[at] ? levels[at] : 0);
                counts[i + 1] = counts[i] + (sea[at] ? 1 : 0);
            }
            for (std::size_t i = 0; i < length; ++i) {
                const std::size_t low = i - std::min(i, radius);
                const std::size_t high = std::min(i + radius + 1, length);
                if (sea[first + i * step])
                    levels[first + i * step] = float((sums[high] - sums[low])
                                                     / double(counts[high] - counts[low]));
            }
        };
        for (int pass = 0; pass < 2; ++pass) {
            for (std::uint32_t row = 0; row < m_height; ++row)
                smoothLine(index(0, row), 1, m_width);
            for (std::uint32_t column = 0; column < m_width; ++column)
                smoothLine(column, m_width, m_height);
        }
        return levels;
    }

    // Finds where the water's surface meets the ground, between each wet point and its dry
    // neighbours. Where the water just ends above lower ground, there is no shore.
    std::vector<SeaMap::Shore> findShores(const std::vector<char> &wet) const
    {
        std::vector<SeaMap::Shore> shores;
        const auto check = [&](std::uint32_t column, std::uint32_t row, std::uint32_t otherColumn,
                               std::uint32_t otherRow) {
            if (wet[index(column, row)] == wet[index(otherColumn, otherRow)])
                return;
            if (!wet[index(column, row)]) {
                std::swap(column, otherColumn);
                std::swap(row, otherRow);
            }
            const float level = m_levels[index(column, row)];
            const float bottom = groundAt(column, row);
            const float land = groundAt(otherColumn, otherRow);
            if (land < level)
                return;
            const float part = (level - bottom) / (land - bottom);
            SeaMap::Shore shore;
            shore.x = std::lerp(float(column), float(otherColumn), part) * m_ground.cellSize;
            shore.z = std::lerp(float(row), float(otherRow), part) * m_ground.cellSize;
            shore.level = level;
            shore.steepness = (land - bottom) / m_ground.cellSize;
            shore.depth = level - bottom;
            shores.push_back(shore);
        };
        for (std::uint32_t row = 0; row < m_height; ++row) {
            for (std::uint32_t column = 0; column < m_width; ++column) {
                if (column + 1 < m_width)
                    check(column, row, column + 1, row);
                if (row + 1 < m_height)
                    check(column, row, column, row + 1);
            }
        }
        return shores;
    }

    // For every point, which shore is the nearest. Points learn it from their neighbours, in one
    // sweep down the map and one back up.
    std::vector<std::uint32_t> nearestShores(std::span<const SeaMap::Shore> shores) const
    {
        std::vector<std::uint32_t> nearest(m_levels.size(), None);
        const auto offer = [&](std::uint32_t column, std::uint32_t row, std::uint32_t shore) {
            std::uint32_t &best = nearest[index(column, row)];
            if (shore != None
                && (best == None
                    || square(shores[shore], column, row) < square(shores[best], column, row)))
                best = shore;
        };
        for (std::uint32_t i = 0; i < shores.size(); ++i) {
            const float column = shores[i].x / m_ground.cellSize;
            const float row = shores[i].z / m_ground.cellSize;
            for (const float c : {std::floor(column), std::ceil(column)}) {
                for (const float r : {std::floor(row), std::ceil(row)})
                    offer(std::min(std::uint32_t(c), m_width - 1),
                          std::min(std::uint32_t(r), m_height - 1), i);
            }
        }

        const auto sweepRow = [&](std::uint32_t row, std::int64_t previous) {
            if (previous >= 0 && previous < m_height) {
                const auto from = std::uint32_t(previous);
                for (std::uint32_t column = 0; column < m_width; ++column) {
                    offer(column, row, nearest[index(column, from)]);
                    if (column > 0)
                        offer(column, row, nearest[index(column - 1, from)]);
                    if (column + 1 < m_width)
                        offer(column, row, nearest[index(column + 1, from)]);
                }
            }
            for (std::uint32_t column = 1; column < m_width; ++column)
                offer(column, row, nearest[index(column - 1, row)]);
            for (std::uint32_t column = m_width - 1; column > 0; --column)
                offer(column - 1, row, nearest[index(column, row)]);
        };
        for (std::uint32_t row = 0; row < m_height; ++row)
            sweepRow(row, std::int64_t(row) - 1);
        for (std::uint32_t row = m_height; row > 0; --row)
            sweepRow(row - 1, row);
        return nearest;
    }

    // Keeps each connected piece of water that reaches the edge of the playfield and is wide enough.
    std::vector<char> keepSea(const std::vector<char> &wet,
                              std::span<const SeaMap::Shore> shores) const
    {
        const std::vector<std::uint32_t> nearest = nearestShores(shores);
        std::vector<char> sea(wet.size());
        std::vector<char> seen(wet.size());
        std::vector<std::size_t> piece;
        for (std::size_t start = 0; start < wet.size(); ++start) {
            if (!wet[start] || seen[start])
                continue;
            piece.assign(1, start);
            seen[start] = 1;
            bool reachesEdge = false;
            bool wide = false;
            const auto visit = [&](std::size_t other) {
                if (wet[other] && !seen[other]) {
                    seen[other] = 1;
                    piece.push_back(other);
                }
            };
            for (std::size_t next = 0; next < piece.size(); ++next) {
                const std::size_t i = piece[next];
                const auto column = std::uint32_t(i % m_width);
                const auto row = std::uint32_t(i / m_width);
                if (column == 0 || row == 0 || column + 1 == m_width || row + 1 == m_height)
                    reachesEdge = true;
                if (nearest[i] == None
                    || square(shores[nearest[i]], column, row) >= SmallestSea * SmallestSea)
                    wide = true;
                if (column > 0)
                    visit(i - 1);
                if (column + 1 < m_width)
                    visit(i + 1);
                if (row > 0)
                    visit(i - m_width);
                if (row + 1 < m_height)
                    visit(i + m_width);
            }
            if (reachesEdge && wide) {
                for (const std::size_t i : piece)
                    sea[i] = 1;
            }
        }
        return sea;
    }

    // Neighbouring points can have different nearest shores, and waves must not change abruptly.
    void smoothSteepness(SeaMap &map) const
    {
        const std::vector<SeaMap::Point> before = map.points;
        for (std::uint32_t row = 1; row + 1 < m_height; ++row) {
            for (std::uint32_t column = 1; column + 1 < m_width; ++column) {
                float sum = 0;
                for (std::uint32_t r = row - 1; r <= row + 1; ++r) {
                    for (std::uint32_t c = column - 1; c <= column + 1; ++c)
                        sum += before[index(c, r)].steepness;
                }
                map.points[index(column, row)].steepness = sum / 9;
            }
        }
    }

    const PlayfieldGround &m_ground;
    std::uint32_t m_width;
    std::uint32_t m_height;
    std::vector<float> m_levels; // of the water, whether or not the ground is higher
    std::vector<float> m_staticTops; // where statics meet the water, Dry elsewhere
    std::span<const PlacedModel> m_statics;
};

} // namespace

SeaMap findSea(const PlayfieldGround &ground, std::span<const WaterTriangle> water,
               std::span<const PlacedModel> statics)
{
    return SeaFinder(ground, water, statics).find();
}

} // namespace neweden

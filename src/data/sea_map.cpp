// SPDX-License-Identifier: GPL-3.0-only
#include "sea_map.h"

#include "model.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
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
// How steep a static's shore is, in metres up for each metre across: its surface's own slope where
// it meets the water, from a gentle ramp that waves wash up to a wall that they hit.
constexpr float LeastStaticSlope = 0.05f;
constexpr float MostStaticSlope = 3; // about 72 degrees, past where spray is at its fullest
constexpr std::int64_t MostSteps = 4096; // cells along one triangle's waterline
constexpr std::int64_t LevelReach = 16; // cells to look for water around a static
constexpr float ExposureStep = 0.5f; // metres between checks of whether a static is above ground

class SeaFinder
{
public:
    SeaFinder(const PlayfieldGround &ground, std::span<const WaterTriangle> water,
              std::span<const PlacedModel> statics)
        : m_ground(ground), m_width(ground.cellsAcross + 1), m_height(ground.cellsDown + 1),
          m_levels(std::size_t(m_width) * m_height, Dry),
          m_staticTops(m_levels.size(), Dry), m_staticSlopes(m_levels.size(), Infinity),
          m_staticDepths(m_levels.size(), 0), m_runUpBarriers(m_levels.size(), 0),
          m_statics(statics)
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
            const float level = levelNear((low[0] + high[0]) / 2, (low[2] + high[2]) / 2);
            if (level == Dry || high[1] < level || low[1] > level + SeaMap::MostRise)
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
    void lowerRoom(SeaMap &map, const std::array<std::array<float, 3>, 3> &corners,
                   float level) const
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
                // What is buried in the ground is no ceiling.
                const float ground = groundUnder(float(column) * SeaMap::RoomCell,
                                                 float(row) * SeaMap::RoomCell);
                if (rise >= 0 && (ground == Infinity || float(height) > ground))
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
        map.cellSize = m_ground.cellSize;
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
                point.impact = shore.steepness * shore.energy;
                // The real ground: the shaders draw the wet sand on it, never on a static.
                point.depth = point.level - bareGroundAt(column, row);
            }
        }
        hideBehindRidges(map, sea);
        for (int i = 0; i < 3; ++i)
            smoothImpact(map);
        findRoom(map);
        return map;
    }

    // Floods from the sea across the land that the waves can run up. Low land that the flood
    // can't reach, because higher ground or a static is in the way, gets no sea. Neither does land
    // below the calm sea that the original's water doesn't cover: it is dry. Where a static stands
    // on such land, the bare ground under it decides, unless the sea reaches up to it.
    void hideBehindRidges(SeaMap &map, const std::vector<char> &sea) const
    {
        const auto bare = [&](std::size_t i) {
            return bareGroundAt(std::uint32_t(i % m_width), std::uint32_t(i / m_width));
        };
        // The waves can run across it: it's land between the calm sea and the highest run-up,
        // with no static on it.
        const auto passable = [&](std::size_t i) {
            const float ground = groundAt(std::uint32_t(i % m_width), std::uint32_t(i / m_width));
            const float level = map.points[i].level;
            return map.points[i].distance != SeaMap::NoSea && ground >= level
                    && ground < level + SeaMap::MostRunUp && !m_runUpBarriers[i];
        };
        std::vector<char> reached = sea;
        std::vector<std::size_t> next;
        for (std::size_t i = 0; i < sea.size(); ++i) {
            if (sea[i])
                next.push_back(i);
        }
        while (!next.empty()) {
            const std::size_t i = next.back();
            next.pop_back();
            const auto column = std::uint32_t(i % m_width);
            const auto row = std::uint32_t(i / m_width);
            const auto offer = [&](std::size_t other) {
                if (!reached[other] && passable(other)) {
                    reached[other] = 1;
                    next.push_back(other);
                }
            };
            if (column > 0)
                offer(i - 1);
            if (column + 1 < m_width)
                offer(i + 1);
            if (row > 0)
                offer(i - m_width);
            if (row + 1 < m_height)
                offer(i + m_width);
        }
        const auto touchesReached = [&](std::size_t i) {
            const auto column = std::uint32_t(i % m_width);
            const auto row = std::uint32_t(i / m_width);
            return (column > 0 && reached[i - 1]) || (column + 1 < m_width && reached[i + 1])
                    || (row > 0 && reached[i - m_width])
                    || (row + 1 < m_height && reached[i + m_width]);
        };
        for (std::size_t i = 0; i < sea.size(); ++i) {
            const SeaMap::Point &point = map.points[i];
            if (sea[i] || reached[i] || point.distance == SeaMap::NoSea
                || m_levels[i] > bare(i) // the original's water covers it
                || bare(i) >= point.level + SeaMap::MostRunUp)
                continue;
            const bool hasStatic = m_runUpBarriers[i]
                    || groundAt(std::uint32_t(i % m_width), std::uint32_t(i / m_width)) > bare(i);
            if (!hasStatic || !touchesReached(i))
                map.points[i].distance = SeaMap::NoSea;
        }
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
    // is cut off from the open sea, so it gets no sea. On a beach, the line where the highest
    // run-up meets it counts too, so that a sea wall stops the run-up and a rock on the sand is
    // hit by it. Only the part of a static above the ground counts, never the part buried in it.
    void addStatic(const PlacedModel &placed)
    {
        if (!placed.model)
            return;
        const auto [low, high] = bounds(placed);
        const float level = levelNear((low[0] + high[0]) / 2, (low[2] + high[2]) / 2);
        if (level == Dry || low[1] > level + SeaMap::MostRunUp || high[1] < level)
            return;

        for (const Model::Part &part : placed.model->parts) {
            for (std::size_t i = 0; i + 2 < part.corners.size(); i += 3) {
                std::array<std::array<float, 3>, 3> corners;
                for (std::size_t k = 0; k < 3; ++k)
                    corners[k] = placed.placement.apply(
                            part.vertices[part.corners[i + k]].position);
                const float slope = slopeOf(corners);
                for (const bool runUp : {false, true}) {
                    const std::vector<std::array<float, 2>> line =
                            waterline(corners, runUp ? level + SeaMap::MostRunUp : level);
                    for (std::size_t k = 0; k < line.size(); ++k)
                        raiseExposed(line[k], line[(k + 1) % line.size()], level, slope, runUp);
                }
            }
        }
    }

    // The height of the ground's surface, on the triangles it is drawn with: every cell is split
    // from its south-east to its north-west corner. Infinity outside the playfield.
    float groundUnder(float x, float z) const
    {
        const float column = x / m_ground.cellSize;
        const float row = z / m_ground.cellSize;
        if (!(column >= 0 && row >= 0 && column < float(m_width - 1) && row < float(m_height - 1)))
            return Infinity;
        const auto c = std::uint32_t(column);
        const auto r = std::uint32_t(row);
        const float u = column - float(c);
        const float v = row - float(r);
        const float southEast = bareGroundAt(c + 1, r);
        const float northWest = bareGroundAt(c, r + 1);
        if (u + v < 1) {
            const float corner = bareGroundAt(c, r);
            return corner + (southEast - corner) * u + (northWest - corner) * v;
        }
        const float corner = bareGroundAt(c + 1, r + 1);
        return corner + (northWest - corner) * (1 - u) + (southEast - corner) * (1 - v);
    }

    // Raises the pieces of a static's line that count: those above the ground's surface right
    // there. The run-up line only counts on land, because in the sea the calm line does.
    void raiseExposed(std::array<float, 2> from, std::array<float, 2> to, float level, float slope,
                      bool runUp)
    {
        const float length = std::hypot(to[0] - from[0], to[1] - from[1]);
        const int steps = std::clamp(int(std::ceil(std::min(length, 1e6f) / ExposureStep)), 1, 4096);
        const float height = runUp ? level + SeaMap::MostRunUp : level;
        std::optional<std::array<float, 2>> start; // of the piece that is above the ground
        std::array<float, 2> last{};
        float depth = 0; // of the water at the piece, at most
        for (int i = 0; i <= steps; ++i) {
            const float part = float(i) / float(steps);
            const std::array<float, 2> place{std::lerp(from[0], to[0], part),
                                             std::lerp(from[1], to[1], part)};
            const float ground = groundUnder(place[0], place[1]);
            const bool counts = ground < height && !(runUp && ground < level);
            if (counts) {
                if (!start)
                    start = place;
                last = place;
                depth = std::max(depth, level - ground);
            }
            // Pieces are no longer than a cell, because the depth can change along the line.
            if (start
                && (!counts || i == steps
                    || std::hypot(place[0] - (*start)[0], place[1] - (*start)[1])
                            >= m_ground.cellSize)) {
                raiseAlong(*start, last, level, slope, depth, runUp);
                start.reset();
                depth = 0;
                if (counts) { // the next piece goes on from here
                    start = place;
                    depth = std::max(level - ground, 0.0f);
                }
            }
        }
    }

    // How many metres the triangle rises for each metre across, within the statics' limits.
    static float slopeOf(const std::array<std::array<float, 3>, 3> &corners)
    {
        const auto &[a, b, c] = corners;
        const std::array<float, 3> u{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        const std::array<float, 3> v{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const float x = u[1] * v[2] - u[2] * v[1];
        const float y = u[2] * v[0] - u[0] * v[2];
        const float z = u[0] * v[1] - u[1] * v[0];
        const float across = std::hypot(x, z);
        if (std::abs(y) * MostStaticSlope <= across)
            return MostStaticSlope;
        return std::max(across / std::abs(y), LeastStaticSlope);
    }

    // The water's level at the nearest point that has water, if there is one within reach. Statics
    // on a beach often stand past the end of the sea's panels.
    float levelNear(float x, float z) const
    {
        const std::size_t middle = nearestPoint(x, z);
        if (middle == None)
            return Dry;
        const auto column = std::int64_t(middle % m_width);
        const auto row = std::int64_t(middle / m_width);
        for (std::int64_t reach = 0; reach <= LevelReach; ++reach) {
            float best = Dry;
            std::int64_t bestSquare = 0;
            for (std::int64_t r = row - reach; r <= row + reach; ++r) {
                for (std::int64_t c = column - reach; c <= column + reach; ++c) {
                    const bool onRing = std::max(std::abs(r - row), std::abs(c - column)) == reach;
                    if (!onRing || r < 0 || c < 0 || r >= m_height || c >= m_width)
                        continue;
                    const float level = m_levels[index(std::uint32_t(c), std::uint32_t(r))];
                    const std::int64_t square = (r - row) * (r - row) + (c - column) * (c - column);
                    if (level != Dry && (best == Dry || square < bestSquare)) {
                        best = level;
                        bestSquare = square;
                    }
                }
            }
            if (best != Dry)
                return best;
        }
        return Dry;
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
    // columns, so that water can't slip through between two raised points. Where several surfaces
    // meet the water at one point, the gentlest decides. The run-up line also marks its points as
    // barriers to the run-up, and only on land: a deck low over the sea has water under it. Depth is
    // that of the water where the static really stands, up to half a cell from the point.
    void raiseAlong(std::array<float, 2> from, std::array<float, 2> to, float level, float slope,
                    float depth, bool runUp)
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
                const auto c = std::uint32_t(column);
                const auto r = std::uint32_t(row);
                const std::size_t i = index(c, r);
                // The nearest point to something on the beach can still lie in the water.
                const bool underWater = m_levels[i] > bareGroundAt(c, r);
                if (underWater != runUp) {
                    if (runUp)
                        m_runUpBarriers[i] = 1;
                    else
                        m_staticDepths[i] = std::max(m_staticDepths[i], depth);
                    if (slope < m_staticSlopes[i]) {
                        m_staticSlopes[i] = slope;
                        m_staticTops[i] = level + slope * m_ground.cellSize;
                    }
                }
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
            // A static's own surface decides, not the sea floor in front of it.
            const float staticSlope = m_staticSlopes[index(otherColumn, otherRow)];
            shore.steepness = staticSlope != Infinity ? staticSlope
                                                      : (land - bottom) / m_ground.cellSize;
            shore.depth = level - bottom;
            shore.energy = energyAt(column, row, std::int64_t(column) - otherColumn,
                                    std::int64_t(row) - otherRow, part * m_ground.cellSize);
            // However near deep water is, no wave is higher than the water before the shore allows.
            const float staticDepth = m_staticDepths[index(otherColumn, otherRow)];
            shore.energy *= std::min((staticDepth > 0 ? staticDepth : shore.depth)
                                             / SeaMap::BreakingDepth,
                                     1.0f);
            // A static standing on the beach is hit only by the run-up, which has less left the
            // higher up the sand it stands.
            const float foot = bareGroundAt(otherColumn, otherRow) - level;
            if (staticSlope != Infinity && foot > 0)
                shore.energy *= std::clamp(1 - foot / SeaMap::MostRunUp, 0.0f, 1.0f);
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

    // The share of the waves' force that reaches a shore. Walks out to sea from its wet point, which
    // lies `before` metres from it, one cell at a time, to where the water is deep enough that the
    // waves don't break. Land on the way, as in a narrow channel, ends it as shallow.
    float energyAt(std::uint32_t column, std::uint32_t row, std::int64_t columnStep,
                   std::int64_t rowStep, float before) const
    {
        // Past this far, almost nothing would be left anyway.
        const float farthest = 4 * SeaMap::FrictionLength;
        const auto mostCells = std::int64_t(std::ceil(farthest / m_ground.cellSize));
        float shallow = farthest; // metres of breaking water before the shore
        for (std::int64_t k = 0; k <= mostCells; ++k) {
            const std::int64_t c = column + k * columnStep;
            const std::int64_t r = row + k * rowStep;
            if (c < 0 || r < 0 || c >= m_width || r >= m_height) {
                shallow = before + float(k) * m_ground.cellSize; // the open sea beyond the edge
                break;
            }
            const auto cc = std::uint32_t(c);
            const auto rr = std::uint32_t(r);
            const float level = m_levels[index(cc, rr)];
            if (level == Dry || groundAt(cc, rr) >= level)
                break;
            if (level - bareGroundAt(cc, rr) >= SeaMap::BreakingDepth) {
                shallow = before + float(k) * m_ground.cellSize;
                break;
            }
        }
        return std::exp(-shallow / SeaMap::FrictionLength);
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
    void smoothImpact(SeaMap &map) const
    {
        const std::vector<SeaMap::Point> before = map.points;
        for (std::uint32_t row = 1; row + 1 < m_height; ++row) {
            for (std::uint32_t column = 1; column + 1 < m_width; ++column) {
                float sum = 0;
                for (std::uint32_t r = row - 1; r <= row + 1; ++r) {
                    for (std::uint32_t c = column - 1; c <= column + 1; ++c)
                        sum += before[index(c, r)].impact;
                }
                map.points[index(column, row)].impact = sum / 9;
            }
        }
    }

    const PlayfieldGround &m_ground;
    std::uint32_t m_width;
    std::uint32_t m_height;
    std::vector<float> m_levels; // of the water, whether or not the ground is higher
    std::vector<float> m_staticTops; // where statics meet the water, Dry elsewhere
    std::vector<float> m_staticSlopes; // of the statics' surfaces there, Infinity elsewhere
    std::vector<float> m_staticDepths; // of the water where they stand in it, 0 elsewhere
    std::vector<char> m_runUpBarriers; // land where statics stop the run-up
    std::span<const PlacedModel> m_statics;
};

} // namespace

SeaMap findSea(const PlayfieldGround &ground, std::span<const WaterTriangle> water,
               std::span<const PlacedModel> statics)
{
    return SeaFinder(ground, water, statics).find();
}

bool SeaMap::isNear(float x, float z, float reach) const
{
    if (points.empty())
        return false;
    const auto nearest = [this](float place, std::uint32_t count) {
        return std::size_t(std::clamp(std::round(place / cellSize), 0.0f, float(count - 1)));
    };
    return points[nearest(z, height) * width + nearest(x, width)].distance > -reach;
}

std::vector<SpraySource> findSpraySources(const SeaMap &sea, float leastStrength)
{
    const auto strengthOf = [](const SeaMap::Shore &shore) {
        const float t = std::clamp((shore.steepness - SpraySource::LeastSteepness)
                                           / (SpraySource::FullSteepness
                                              - SpraySource::LeastSteepness),
                                   0.0f, 1.0f);
        return t * t * (3 - 2 * t) * shore.energy;
    };
    std::vector<char> taken(sea.shores.size());
    for (std::size_t i = 0; i < sea.shores.size(); ++i) {
        const SeaMap::Shore &shore = sea.shores[i];
        taken[i] = shore.steepness < SpraySource::LeastSteepness
                || strengthOf(shore) < leastStrength;
    }

    // Each source starts at the first shore left, and takes every other within its reach.
    std::vector<SpraySource> sources;
    for (std::size_t first = 0; first < sea.shores.size(); ++first) {
        if (taken[first])
            continue;
        SpraySource &source = sources.emplace_back();
        double x = 0;
        double z = 0;
        for (std::size_t i = first; i < sea.shores.size(); ++i) {
            const SeaMap::Shore &shore = sea.shores[i];
            if (taken[i]
                || std::hypot(shore.x - sea.shores[first].x, shore.z - sea.shores[first].z)
                        > SpraySource::Reach)
                continue;
            taken[i] = 1;
            source.shores.push_back(i);
            source.strength = std::max(source.strength, strengthOf(shore));
            x += shore.x;
            z += shore.z;
        }
        source.x = float(x / double(source.shores.size()));
        source.z = float(z / double(source.shores.size()));
        source.level = sea.shores[first].level;
    }
    return sources;
}

} // namespace neweden

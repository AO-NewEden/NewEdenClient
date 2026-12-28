// SPDX-License-Identifier: GPL-3.0-only
#include "water_mesh.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace neweden {

namespace {

constexpr int IntoBank = 2; // cells of a river's grid that its surface goes on past the last wet one
constexpr float Film = 0.25f; // metres of water that are only a film where there should be more, or none
constexpr float SameLevel = 0.5f; // metres within which a lake's water joins a river's
constexpr float FarAbove = 2; // metres that a river's water is above another's to be drawn over it
constexpr float BesideCut = 8; // metres to each side of a cut that the river's surface ends there too
constexpr float PastFoot = 12; // metres past a fall's foot that its river's planes may go on
constexpr float BesidePool = 24; // and to each side of the fall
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
    if (a.grid == b.grid)
        corner.shown = std::lerp(a.shown, b.shown, share);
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
    middle.x = middle.z = middle.level = middle.shown = 0;
    for (const Corner &corner : polygon) {
        middle.shown += corner.shown / float(polygon.size());
        middle.x += corner.x / float(polygon.size());
        middle.z += corner.z / float(polygon.size());
        middle.level += corner.level / float(polygon.size());
        if (corner.grid < 0)
            middle.grid = -1; // beside a river, but not on its grid
    }
    return middle;
}

// The part of the polygon on one side of a line, where how far a corner is inside is above 0.
template<typename Inside>
Polygon clipped(const Polygon &polygon, const Inside &inside)
{
    Polygon kept;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const Corner &a = polygon[i];
        const Corner &b = polygon[(i + 1) % polygon.size()];
        const float ofA = inside(a), ofB = inside(b);
        if (ofA >= -OnLine)
            kept.push_back(a);
        if ((ofA > OnLine && ofB < -OnLine) || (ofA < -OnLine && ofB > OnLine))
            kept.push_back(between(a, b, ofA / (ofA - ofB)));
    }
    // What only touches the line has nothing inside it.
    const bool isAny = std::ranges::any_of(
            kept, [&inside](const Corner &corner) { return inside(corner) > OnLine; });
    return isAny ? kept : Polygon();
}

float lipOf(const WaterCut &cut)
{
    return cut.rows.empty() ? cut.along : cut.rows.back();
}

bool isBeside(const WaterCut &cut, float across)
{
    return across >= cut.columns.front() - BesideCut && across <= cut.columns.back() + BesideCut;
}

// Whether two falls come into a hole from two of its sides, so that the middle of each one's lip is
// past the other's. On two sides of an island each is before the other's.
bool shareHole(const WaterCut &a, const WaterCut &b)
{
    const auto isPast = [](const WaterCut &one, const WaterCut &other) {
        const float across = (one.columns.front() + one.columns.back()) / 2;
        Corner lip;
        lip.x = one.way[0] * lipOf(one) - one.way[1] * across;
        lip.z = one.way[1] * lipOf(one) + one.way[0] * across;
        return alongOf(other, lip) > lipOf(other) + OnLine;
    };
    return isPast(a, b) && isPast(b, a);
}

// Of a polygon past the cut's lip, what is still the lake before the lip of another fall into the
// same hole.
void addAroundHole(const WaterCut &cut, std::span<const WaterCut> cuts, Polygon past,
                   std::vector<Polygon> &left)
{
    for (const WaterCut &other : cuts) {
        if (past.size() < 3)
            return;
        const Corner middle = middleOf(past);
        if (&other == &cut || other.columns.empty() || std::abs(middle.level - other.level) > FarAbove
            || !isBeside(other, acrossOf(other, middle)) || !shareHole(cut, other))
            continue;
        const auto before = [&other](const Corner &at) { return lipOf(other) - alongOf(other, at); };
        Polygon kept = clipped(past, before);
        if (kept.size() >= 3)
            left.push_back(std::move(kept));
        past = clipped(past, [&before](const Corner &at) { return -before(at); });
    }
}

// What the cut leaves of the polygon, if it's water that the cut ends: what lies before its line,
// and beside the fall's surface also what lies before the lip. It's one of the cuts.
void addBefore(const WaterCut &cut, std::span<const WaterCut> cuts, const Polygon &polygon,
               std::vector<Polygon> &left)
{
    const Corner middle = middleOf(polygon);
    const float across = acrossOf(cut, middle);
    // Past the lip nothing joins the river's own water up there to the pool: only the fall does.
    if (!cut.columns.empty() && cut.grid >= 0 && middle.grid == cut.grid) {
        const auto [low, high] = std::ranges::minmax(polygon, {}, &Corner::level);
        const float lip = cut.rows.empty() ? cut.along : cut.rows.back();
        const float along = alongOf(cut, middle);
        if (low.level < cut.above && high.level >= cut.above && high.level - low.level > FarAbove
            && along > lip && along <= cut.end + BesidePool
            && across >= cut.columns.front() - BesidePool
            && across <= cut.columns.back() + BesidePool)
            return;
    }
    if (cut.columns.empty() || middle.level < cut.above || alongOf(cut, middle) > cut.end) {
        left.push_back(polygon);
        return;
    }
    if (!isBeside(cut, across)) {
        // Whole, with a corner where the line splits the one next to it.
        Polygon whole;
        for (std::size_t i = 0; i < polygon.size(); ++i) {
            const Corner &a = polygon[i];
            const Corner &b = polygon[(i + 1) % polygon.size()];
            whole.push_back(a);
            if (!isBeside(cut, acrossOf(cut, a) + acrossOf(cut, b) - across))
                continue;
            std::vector<float> shares;
            const float ofA = alongOf(cut, a), ofB = alongOf(cut, b);
            for (const float line : {cut.along, cut.rows.empty() ? cut.along : cut.rows.back()}) {
                if (std::min(ofA, ofB) < line - OnLine && std::max(ofA, ofB) > line + OnLine)
                    shares.push_back((line - ofA) / (ofB - ofA));
            }
            std::ranges::sort(shares);
            const auto [from, to] = std::ranges::unique(shares);
            shares.erase(from, to);
            for (const float share : shares)
                whole.push_back(between(a, b, share));
        }
        left.push_back(std::move(whole));
        return;
    }
    const auto add = [&left](Polygon part) {
        if (part.size() >= 3)
            left.push_back(std::move(part));
    };
    add(clipped(polygon, [&cut](const Corner &at) { return cut.along - alongOf(cut, at); }));
    addAroundHole(cut, cuts,
                  clipped(polygon, [&cut](const Corner &at) { return alongOf(cut, at) - lipOf(cut); }),
                  left);
    if (cut.rows.empty())
        return;
    const Polygon beyond = clipped(
            clipped(polygon, [&cut](const Corner &at) { return alongOf(cut, at) - cut.along; }),
            [&cut](const Corner &at) { return cut.rows.back() - alongOf(cut, at); });
    add(clipped(beyond, [&cut](const Corner &at) { return cut.columns.front() - acrossOf(cut, at); }));
    add(clipped(beyond, [&cut](const Corner &at) { return acrossOf(cut, at) - cut.columns.back(); }));
}

// Adds what is found on a line of a fall's surface to its places there, within its first and last.
void addPlaces(std::vector<float> &places, std::vector<float> found)
{
    const float first = places.front(), last = places.back();
    std::erase_if(found, [first, last](float place) { return place < first || place > last; });
    places.insert(places.end(), found.begin(), found.end());
    std::ranges::sort(places);
    // Of those that are all but the same, the first.
    const auto [from, to] =
            std::ranges::unique(places, [](float a, float b) { return b - a <= OnLine; });
    places.erase(from, to);
}

// The polygon with a corner at each of the places along those of its edges that lie on a line.
template<typename On, typename Along>
Polygon withPlaces(const Polygon &polygon, const std::vector<float> &places, const On &isOn,
                   const Along &along)
{
    Polygon joined;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const Corner &a = polygon[i];
        const Corner &b = polygon[(i + 1) % polygon.size()];
        joined.push_back(a);
        if (!isOn(a) || !isOn(b))
            continue;
        const float fromA = along(a), toB = along(b);
        std::vector<float> inside;
        for (const float place : places) {
            if (place > std::min(fromA, toB) + OnLine && place < std::max(fromA, toB) - OnLine)
                inside.push_back(place);
        }
        if (toB < fromA)
            std::ranges::reverse(inside);
        for (const float place : inside)
            joined.push_back(between(a, b, (place - fromA) / (toB - fromA)));
    }
    return joined;
}

float levelOf(const RiverGrid &grid, std::size_t cell)
{
    return std::isnan(grid.held[cell]) ? grid.levels[cell] : grid.held[cell];
}

// Whether a cell has water that shows. A film doesn't, where some has run over the banks or is left
// where the river has sunk: its surface would hang in the air over ground that falls away.
bool isWet(const RiverGrid &grid, std::size_t cell)
{
    const float depth = levelOf(grid, cell) - grid.ground[cell];
    if (!std::isnan(grid.held[cell]))
        return depth > 0;
    const float full = grid.refilled[cell] - grid.ground[cell];
    return depth > (full > 0 ? std::min(full / 2, Film) : Film); // not if it's no number
}

// Takes away what a river has of water below its own fall, other than on its own course: it ran
// around the fall and down the banks, while the fall already brings down all that the river has.
void dryBelow(const WaterCut &cut, RiverGrid &grid, std::unordered_set<std::size_t> &dried)
{
    if (cut.columns.empty())
        return;
    const float lip = cut.rows.empty() ? cut.along : cut.rows.back();
    for (std::uint32_t row = 0; row < grid.rows; ++row) {
        for (std::uint32_t column = 0; column < grid.columns; ++column) {
            const std::size_t cell = grid.index(column, row);
            if (!std::isnan(grid.held[cell]) || std::isnan(grid.levels[cell]))
                continue;
            Corner middle;
            middle.x = grid.x + (float(column) + 0.5f) * grid.cellSize;
            middle.z = grid.z + (float(row) + 0.5f) * grid.cellSize;
            const float along = alongOf(cut, middle), across = acrossOf(cut, middle);
            const auto isWithin = [&](float beside) {
                return across >= cut.columns.front() - beside && across <= cut.columns.back() + beside;
            };
            // The game's planes can go on past the lip, and the river's own water with them, before it
            // finds its way out: that stands on the pool's bed there, high up in the fall. Or it runs
            // down the cliff, already far below its plane.
            const bool hasFallen = grid.refilled[cell] - grid.levels[cell] > FarAbove;
            const bool isOverPool = grid.refilled[cell] >= cut.above
                    && (grid.ground[cell] < cut.above || hasFallen)
                    && along > lip + grid.cellSize && along <= cut.end + PastFoot
                    && isWithin(BesidePool);
            if (!isOverPool && (!std::isnan(grid.refilled[cell]) || !isWithin(BesideCut)))
                continue;
            // What stands higher only from the lip to the fall's foot: elsewhere the river still runs.
            if (isOverPool || grid.levels[cell] < cut.above ? along > cut.along
                                                            : along > lip && along <= cut.end + PastFoot) {
                grid.levels[cell] = std::numeric_limits<float>::quiet_NaN();
                dried.insert(cell);
            }
        }
    }
}

class Builder
{
public:
    Builder(std::span<const WaterBody> bodies, const PlayfieldGround &ground,
            std::span<const RiverGrid> grids,
            std::span<const std::unordered_set<std::size_t>> dried, const SeaMap &sea)
        : m_bodies(bodies), m_ground(ground), m_grids(grids), m_dried(dried), m_sea(sea),
          m_levels(bodies.size()), m_across(ground.gridWidth - 1), m_down(ground.gridHeight - 1),
          m_gridOf(std::size_t(m_across) * m_down, -1), m_also(grids.size())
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

    // Which grid draws each cell of the ground, if several reach it: the one whose own body is there,
    // or else whose water runs there, or else beside whose water it is.
    void claimCells()
    {
        enum Claim : char { None, Reaches, Beside, Runs, Own };
        std::vector<Claim> claims(m_gridOf.size(), None);
        const auto claim = [&](std::int64_t column, std::int64_t row, std::size_t g, Claim by) {
            if (!isInside(column, row) || claims[cellAt(column, row)] >= by)
                return;
            claims[cellAt(column, row)] = by;
            m_gridOf[cellAt(column, row)] = std::int32_t(g);
        };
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
                    const bool own = m_levels[grid.body].contains(
                            std::uint32_t(row) * m_ground.gridWidth + std::uint32_t(column));
                    claim(column, row, g, own ? Own : Reaches);
                }
            }
            const auto underneath = [&](float origin, std::int64_t cell) {
                return std::int64_t(std::floor((origin + (float(cell) + 0.5f) * grid.cellSize) / size));
            };
            for (std::int64_t row = 0; row < grid.rows; ++row) {
                for (std::int64_t column = 0; column < grid.columns; ++column) {
                    const std::size_t cell = grid.index(std::uint32_t(column), std::uint32_t(row));
                    if (!std::isnan(grid.held[cell]) || !isWet(grid, cell))
                        continue; // held water is another's
                    claim(underneath(grid.x, column), underneath(grid.z, row), g, Runs);
                    for (std::int64_t r = std::max<std::int64_t>(row - IntoBank, 0);
                         r <= std::min<std::int64_t>(row + IntoBank, grid.rows - 1); ++r) {
                        for (std::int64_t c = std::max<std::int64_t>(column - IntoBank, 0);
                             c <= std::min<std::int64_t>(column + IntoBank, grid.columns - 1); ++c)
                            claim(underneath(grid.x, c), underneath(grid.z, r), g, Beside);
                    }
                }
            }
        }
        // A pool reaches to the foot of the cliff that another river falls over, far under its
        // water; and where the other's own water is gone, there is only this one's.
        for (std::size_t g = 0; g < m_grids.size(); ++g) {
            const RiverGrid &grid = m_grids[g];
            for (std::uint32_t row = 0; row < grid.rows; ++row) {
                for (std::uint32_t column = 0; column < grid.columns; ++column) {
                    const float x = grid.x + (float(column) + 0.5f) * grid.cellSize;
                    const float z = grid.z + (float(row) + 0.5f) * grid.cellSize;
                    const std::int32_t over = gridOver(std::int64_t(std::floor(x / m_ground.cellSize)),
                                                       std::int64_t(std::floor(z / m_ground.cellSize)));
                    if (over < 0 || over == std::int32_t(g))
                        continue;
                    const std::optional<float> level = levelNear(grid, x, z);
                    if (!level)
                        continue;
                    const std::optional<float> others = levelNear(m_grids[std::size_t(over)], x, z);
                    if (!others || *others > *level + FarAbove)
                        m_also[g].insert(grid.index(column, row));
                }
            }
        }
    }

    // The level of the grid's own water at a place, or of that so near that its surface reaches it.
    static std::optional<float> levelNear(const RiverGrid &grid, float x, float z)
    {
        const auto column = std::int64_t(std::floor((x - grid.x) / grid.cellSize));
        const auto row = std::int64_t(std::floor((z - grid.z) / grid.cellSize));
        float sum = 0;
        int count = 0;
        for (std::int64_t r = std::max<std::int64_t>(row - IntoBank, 0);
             r <= std::min<std::int64_t>(row + IntoBank, std::int64_t(grid.rows) - 1); ++r) {
            for (std::int64_t c = std::max<std::int64_t>(column - IntoBank, 0);
                 c <= std::min<std::int64_t>(column + IntoBank, std::int64_t(grid.columns) - 1); ++c) {
                const std::size_t cell = grid.index(std::uint32_t(c), std::uint32_t(r));
                if (std::isnan(grid.held[cell]) && isWet(grid, cell)) {
                    sum += grid.levels[cell];
                    ++count;
                }
            }
        }
        return count > 0 ? std::optional(sum / float(count)) : std::nullopt;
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

    // Whether a corner of a grid is so near to water that isn't drawn that it would get its level from
    // that once it runs: RiverWaterPicture still has it there.
    bool isByDried(std::size_t g, std::int64_t column, std::int64_t row) const
    {
        if (m_dried[g].empty())
            return false;
        const RiverGrid &grid = m_grids[g];
        // As there: of the four cells at it, or only if those have no water, of those farther out.
        for (const std::int64_t around : {std::int64_t(1), std::int64_t(IntoBank + 1)}) {
            bool isAnyWet = false;
            for (std::int64_t r = std::max<std::int64_t>(row - around, 0);
                 r < std::min<std::int64_t>(row + around, grid.rows); ++r) {
                for (std::int64_t c = std::max<std::int64_t>(column - around, 0);
                     c < std::min<std::int64_t>(column + around, grid.columns); ++c) {
                    const std::size_t cell = grid.index(std::uint32_t(c), std::uint32_t(r));
                    if (m_dried[g].contains(cell))
                        return true;
                    isAnyWet = isAnyWet || isWet(grid, cell);
                }
            }
            if (isAnyWet)
                return false;
        }
        return false;
    }

    void addRiver(std::size_t g, std::vector<Polygon> &found) const
    {
        const RiverGrid &grid = m_grids[g];
        const auto columns = std::int64_t(grid.columns);
        const auto rows = std::int64_t(grid.rows);
        // Of the cells around a corner of the grid that have water, the average level: of the four at
        // it, or else of those near enough for the surface to reach that corner, or within a cell of
        // the ground. Of these only the water that is nearest: beside a fall there is also that below
        // or above it, and no water stands in between.
        const auto reach = std::int64_t(std::lround(m_ground.cellSize / grid.cellSize));
        // Of the planes instead, where the simulated water isn't all shown.
        const auto cornerLevel = [&](std::int64_t column, std::int64_t row, bool ofPlanes) {
            const auto levelAt = [&](std::size_t cell) {
                return ofPlanes && !std::isnan(grid.refilled[cell]) ? grid.refilled[cell]
                                                                    : levelOf(grid, cell);
            };
            float lowest = std::numeric_limits<float>::infinity();
            for (const std::int64_t around : {std::int64_t(1), std::max<std::int64_t>(reach, IntoBank + 1)}) {
                std::vector<float> levels;
                float nearest = std::numeric_limits<float>::infinity(), ofNearest = 0;
                for (std::int64_t r = std::max<std::int64_t>(row - around, 0);
                     r <= std::min(row + around, rows) - 1; ++r) {
                    for (std::int64_t c = std::max<std::int64_t>(column - around, 0);
                         c <= std::min(column + around, columns) - 1; ++c) {
                        const std::size_t cell = grid.index(std::uint32_t(c), std::uint32_t(r));
                        lowest = std::min(lowest, grid.ground[cell]);
                        if (!isWet(grid, cell))
                            continue;
                        levels.push_back(levelAt(cell));
                        const float away = std::hypot(float(c - column) + 0.5f, float(r - row) + 0.5f);
                        if (away < nearest) {
                            nearest = away;
                            ofNearest = levels.back();
                        }
                    }
                }
                float sum = 0;
                int count = 0;
                for (const float level : levels) {
                    if (around > 1 && std::abs(level - ofNearest) > FarAbove)
                        continue;
                    sum += level;
                    ++count;
                }
                if (count > 0)
                    return sum / float(count);
            }
            return lowest;
        };
        // The lowest ground of the four cells at a corner, if none of them has water.
        const auto dryGround = [&](std::int64_t column, std::int64_t row) {
            float lowest = std::numeric_limits<float>::infinity();
            for (std::int64_t r = std::max<std::int64_t>(row - 1, 0); r <= std::min(row, rows - 1); ++r) {
                for (std::int64_t c = std::max<std::int64_t>(column - 1, 0);
                     c <= std::min(column, columns - 1); ++c) {
                    const std::size_t cell = grid.index(std::uint32_t(c), std::uint32_t(r));
                    if (isWet(grid, cell))
                        return std::numeric_limits<float>::infinity();
                    lowest = std::min(lowest, grid.ground[cell]);
                }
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
                    || (m_gridOf[cellAt(under.first, under.second)] != std::int32_t(g)
                        && !m_also[g].contains(cell)))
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
                std::size_t buried = 0;
                for (const auto &[c, r] : {std::pair(column, row), std::pair(column + 1, row),
                                           std::pair(column + 1, row + 1), std::pair(column, row + 1)}) {
                    const float cornerX = grid.x + float(c) * grid.cellSize;
                    const float cornerZ = grid.z + float(r) * grid.cellSize;
                    const bool byDried = isByDried(g, c, r);
                    const float shown = byDried ? 0 : shownAt(grid, cornerX, cornerZ);
                    float level = cornerLevel(c, r, shown < 1);
                    // Between the river above and the pool below, their average would stand out of the
                    // bank beside the fall.
                    if (const float bank = byDried ? dryGround(c, r) : level; bank < level) {
                        level = bank;
                        ++buried;
                    }
                    square.push_back({cornerX, cornerZ, level, type, std::int32_t(g), shown});
                }
                if (buried < square.size() && !isAllSea(square))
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

    // Whether a body's water at a cell of the ground that a grid draws is so far above that grid's own
    // that nothing draws it yet: the lake that falls into a pool, whose grid reaches under it.
    bool isFarAbove(std::size_t body, float level, std::int64_t column, std::int64_t row) const
    {
        const float size = m_ground.cellSize;
        const float x = (float(column) + 0.5f) * size, z = (float(row) + 0.5f) * size;
        for (const RiverGrid &grid : m_grids) {
            if (grid.body == body && x >= grid.x && z >= grid.z
                && x <= grid.x + float(grid.columns) * grid.cellSize
                && z <= grid.z + float(grid.rows) * grid.cellSize)
                return false; // its own grid does
        }
        const RiverGrid &over = m_grids[std::size_t(gridOver(column, row))];
        const auto from = [size](std::int64_t cell, float origin, float cellSize) {
            return std::max<std::int64_t>(std::lround((float(cell) * size - origin) / cellSize), 0);
        };
        const auto cells = std::max<std::int64_t>(std::lround(size / over.cellSize), 1);
        const std::int64_t left = from(column, over.x, over.cellSize);
        const std::int64_t low = from(row, over.z, over.cellSize);
        for (std::int64_t r = low; r < std::min<std::int64_t>(low + cells, over.rows); ++r) {
            for (std::int64_t c = left; c < std::min<std::int64_t>(left + cells, over.columns); ++c) {
                const std::size_t cell = over.index(std::uint32_t(c), std::uint32_t(r));
                if (over.held[cell] > over.ground[cell])
                    return false; // that grid keeps it at its level, and draws it
            }
        }
        const std::optional<float> below = levelNear(over, x, z);
        return level > (below ? *below : m_bodies[over.body].level) + FarAbove;
    }

    void addLakes(std::vector<Polygon> &found) const
    {
        const float size = m_ground.cellSize;
        // The highest body that is wet at a corner of each cell whose water there no river's grid draws.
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
                    if (!isInside(c, r) || (gridOver(c, r) >= 0 && !isFarAbove(b, level, c, r)))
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
                Corner corner{float(c) * size, float(r) * size, levelBeside(body, c, r), type, -1, 1};
                for (const auto &[dc, dr] : {std::pair(-1, -1), std::pair(0, -1), std::pair(-1, 0),
                                             std::pair(0, 0)}) {
                    const std::int32_t grid = gridOver(c + dc, r + dr);
                    if (grid >= 0 && joins(std::size_t(grid), corner)) {
                        corner.grid = grid;
                        corner.shown = shownAt(m_grids[std::size_t(grid)], corner.x, corner.z);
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
                    corner.shown = shownAt(m_grids[std::size_t(over)], corner.x, corner.z);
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
                if (!isWet(grid, cell))
                    continue;
                // The body's own water is shown at its planes' level here, whatever it runs at.
                const float level = std::isnan(grid.refilled[cell]) ? levelOf(grid, cell)
                                                                    : grid.refilled[cell];
                if (std::abs(level - corner.level) < SameLevel)
                    return true;
            }
        }
        return false;
    }

    std::span<const WaterBody> m_bodies;
    const PlayfieldGround &m_ground;
    std::span<const RiverGrid> m_grids;
    std::span<const std::unordered_set<std::size_t>> m_dried; // of each grid, see dryBelow()
    const SeaMap &m_sea;
    std::vector<std::unordered_map<std::uint32_t, float>> m_levels; // of each body, by point
    std::uint32_t m_across; // cells of the ground
    std::uint32_t m_down;
    std::vector<std::int32_t> m_gridOf; // which grid draws each of them; -1 for none
    // Of each grid, those of its own cells that it draws where another grid has the ground.
    std::vector<std::unordered_set<std::size_t>> m_also;
};

} // namespace

WaterMesh buildWaterMesh(std::span<const WaterBody> bodies, const PlayfieldGround &ground,
                         std::span<const RiverGrid> grids, const SeaMap &sea,
                         std::span<WaterCut> cuts)
{
    WaterMesh mesh;
    if (ground.gridWidth < 2 || ground.gridHeight < 2)
        return mesh;
    std::vector<RiverGrid> rivers(grids.begin(), grids.end());
    std::vector<std::unordered_set<std::size_t>> dried(rivers.size());
    for (const WaterCut &cut : cuts) {
        if (cut.grid >= 0 && std::size_t(cut.grid) < rivers.size())
            dryBelow(cut, rivers[std::size_t(cut.grid)], dried[std::size_t(cut.grid)]);
    }
    std::vector<Polygon> polygons = Builder(bodies, ground, rivers, dried, sea).polygons();
    for (const WaterCut &cut : cuts) {
        if (cut.columns.empty())
            continue;
        std::vector<Polygon> left;
        left.reserve(polygons.size());
        for (const Polygon &polygon : polygons)
            addBefore(cut, cuts, polygon, left);
        polygons = std::move(left);
    }
    // Only once all are cut: a cut around a corner puts corners on the lines of the one before it.
    for (WaterCut &cut : cuts) {
        if (cut.columns.empty())
            continue;
        const auto along = [&cut](const Corner &corner) { return alongOf(cut, corner); };
        const auto across = [&cut](const Corner &corner) { return acrossOf(cut, corner); };
        const auto isOnLine = [&](const Corner &corner) {
            return std::abs(along(corner) - cut.along) <= OnLine;
        };
        // On the surface's two sides, from the line to the lip.
        const auto isOnSide = [&, first = cut.columns.front(),
                               last = cut.columns.back()](const Corner &corner) {
            return !cut.rows.empty() && along(corner) >= cut.along - OnLine
                    && along(corner) <= cut.rows.back() + OnLine
                    && (std::abs(across(corner) - first) <= OnLine
                        || std::abs(across(corner) - last) <= OnLine);
        };
        std::vector<float> columns, rows;
        for (const Polygon &polygon : polygons) {
            if (middleOf(polygon).level < cut.above)
                continue;
            for (const Corner &corner : polygon) {
                if (isOnLine(corner))
                    columns.push_back(across(corner));
                if (isOnSide(corner))
                    rows.push_back(along(corner));
            }
        }
        addPlaces(cut.columns, std::move(columns));
        if (!cut.rows.empty())
            addPlaces(cut.rows, std::move(rows));
        for (Polygon &polygon : polygons) {
            if (middleOf(polygon).level < cut.above)
                continue;
            polygon = withPlaces(polygon, cut.columns, isOnLine, across);
            polygon = withPlaces(polygon, cut.rows, isOnSide, along);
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

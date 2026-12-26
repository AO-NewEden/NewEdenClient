// SPDX-License-Identifier: GPL-3.0-only
#include "river_grid.h"

#include "fall_lip.h"
#include "model.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <queue>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace neweden {

namespace {

constexpr float None = std::numeric_limits<float>::quiet_NaN();
constexpr float Margin = 2; // of the ground's cells, around the waterways

constexpr float LakeReach = 80; // metres that a grid goes into the lake at the head of a river
constexpr float LakeDrifts = 0.45f; // of ShallowWater::Settings::runsAt: how fast that lake drifts
constexpr float Higher = 0.5f; // metres above a body from which another's water is not beside it
constexpr float ShoreRise = 1; // metres above a lake with no way out that its shores hold it in
constexpr float Thin = 1; // metres: what is no wider can stand between the middles of larger cells
constexpr float MostObstructed = 0.9f; // of a cell: some of it is still water
constexpr float Fades = 40; // metres from a cut within which the simulated water shows less and less

std::uint32_t nearestPoint(const PlayfieldGround &ground, float x, float z)
{
    const auto column = std::uint32_t(
            std::clamp(std::lround(x / ground.cellSize), 0l, long(ground.gridWidth) - 1));
    const auto row = std::uint32_t(
            std::clamp(std::lround(z / ground.cellSize), 0l, long(ground.gridHeight) - 1));
    return row * ground.gridWidth + column;
}

using Triangle = std::array<std::array<float, 3>, 3>;

// Where a triangle passes over or under the middle of a cell.
struct Crossing
{
    std::size_t cell = 0;
    float height = 0;
    bool facesUp = false;
};

// A stretch of something solid over the middle of a cell.
struct Solid
{
    std::size_t cell = 0;
    float bottom = 0;
    float top = 0;
};

// Whether the place is under the triangle. One on an edge that two triangles share is under
// exactly one of them.
bool isUnder(const Triangle &corners, float x, float z)
{
    bool inside = false;
    for (std::size_t k = 0; k < 3; ++k) {
        const std::array<float, 3> *from = &corners[k];
        const std::array<float, 3> *to = &corners[(k + 1) % 3];
        if (*to < *from) // the same sum for both triangles
            std::swap(from, to);
        const auto &a = *from;
        const auto &b = *to;
        if ((a[2] > z) != (b[2] > z)
            && x < a[0] + (double(z) - a[2]) / (double(b[2]) - a[2]) * (double(b[0]) - a[0]))
            inside = !inside;
    }
    return inside;
}

// Only in the cells that are wanted, of which there is a value for each; or in all if there is none.
void addCrossings(const RiverGrid &grid, const Triangle &corners, std::span<const char> wanted,
                  std::vector<Crossing> &crossings)
{
    const auto &[a, b, c] = corners;
    // Positive where it faces up.
    const double area = (double(b[2]) - a[2]) * (double(c[0]) - a[0])
            - (double(b[0]) - a[0]) * (double(c[2]) - a[2]);
    if (area == 0)
        return;
    const auto [left, right] = std::minmax({a[0], b[0], c[0]});
    const auto [south, north] = std::minmax({a[2], b[2], c[2]});
    const auto [low, high] = std::minmax({a[1], b[1], c[1]});
    const auto cellOf = [&grid](float place, float start, std::uint32_t count) {
        return std::uint32_t(
                std::clamp(std::floor((place - start) / grid.cellSize), 0.0f, float(count - 1)));
    };
    const std::uint32_t lastRow = cellOf(north, grid.z, grid.rows);
    const std::uint32_t lastColumn = cellOf(right, grid.x, grid.columns);
    for (std::uint32_t row = cellOf(south, grid.z, grid.rows); row <= lastRow; ++row) {
        for (std::uint32_t column = cellOf(left, grid.x, grid.columns); column <= lastColumn;
             ++column) {
            if (!wanted.empty() && !wanted[grid.index(column, row)])
                continue;
            const float x = grid.x + (float(column) + 0.5f) * grid.cellSize;
            const float z = grid.z + (float(row) + 0.5f) * grid.cellSize;
            if (!isUnder(corners, x, z))
                continue;
            const double dx = double(x) - a[0];
            const double dz = double(z) - a[2];
            const double toB = (dz * (double(c[0]) - a[0]) - dx * (double(c[2]) - a[2])) / area;
            const double toC = (dx * (double(b[2]) - a[2]) - dz * (double(b[0]) - a[0])) / area;
            const double height =
                    a[1] + toB * (double(b[1]) - a[1]) + toC * (double(c[1]) - a[1]);
            crossings.push_back(
                    {grid.index(column, row), std::clamp(float(height), low, high), area > 0});
        }
    }
}

// Whether a material can have holes in it, by its texture: leaves, but also some ruins and walls.
bool canHaveHoles(const Model::Material &material)
{
    return material.blend != Model::Blend::None || material.cutoff > 0
            || !material.hidesWhatIsBehind;
}

// The solid stretches of a placed model's parts, either those that can have holes or the others,
// from the top down in each cell: a face that points up begins one and a face that points down
// ends it. What has no underside goes on into the ground, except for what can have holes: that is
// a sheet, such as leaves.
void addSolids(const RiverGrid &grid, const PlacedModel &placed, bool withHoles,
               std::span<const char> wanted, std::vector<Solid> &solids)
{
    const float endX = grid.x + float(grid.columns) * grid.cellSize;
    const float endZ = grid.z + float(grid.rows) * grid.cellSize;
    std::vector<Crossing> crossings;
    for (const Model::Part &part : placed.model->parts) {
        const Model::Material &material = placed.model->materials[part.material];
        if (material.blend == Model::Blend::Add || canHaveHoles(material) != withHoles)
            continue; // what is added is only light
        for (std::size_t i = 0; i + 2 < part.corners.size(); i += 3) {
            Triangle corners;
            for (std::size_t k = 0; k < 3; ++k)
                corners[k] = placed.placement.apply(part.vertices[part.corners[i + k]].position);
            const auto &[a, b, c] = corners;
            if (std::max({a[0], b[0], c[0]}) < grid.x || std::min({a[0], b[0], c[0]}) > endX
                || std::max({a[2], b[2], c[2]}) < grid.z || std::min({a[2], b[2], c[2]}) > endZ)
                continue;
            addCrossings(grid, corners, wanted, crossings);
        }
    }
    std::ranges::sort(crossings, [](const Crossing &a, const Crossing &b) {
        return std::tuple(a.cell, -a.height, !a.facesUp) < std::tuple(b.cell, -b.height, !b.facesUp);
    });
    int inside = 0; // of how many of the model's shapes
    float top = 0;
    for (std::size_t i = 0; i < crossings.size(); ++i) {
        const Crossing &crossing = crossings[i];
        if (crossing.facesUp) {
            if (inside++ == 0)
                top = crossing.height;
        } else if (inside > 0 && --inside == 0) {
            solids.push_back({crossing.cell, crossing.height, top});
        }
        if (i + 1 == crossings.size() || crossings[i + 1].cell != crossing.cell) {
            // One shape may lie in another without an underside of its own, such as a road in the
            // rails of its bridge: the lowest face is still where it all ends.
            if (inside > 0 && !withHoles)
                solids.push_back({crossing.cell,
                                  crossing.facesUp ? -std::numeric_limits<float>::infinity()
                                                   : crossing.height,
                                  top});
            inside = 0;
        }
    }
}

// The water's level in cells that are each "finer" by "finer" of a grid's; no number where there is none.
struct Surface
{
    std::span<const float> levels;
    std::uint32_t finer = 1;
};

// Adds where a placed model's walls are all around the middle of a cell at the water's surface. The
// game has pillars that are only walls, without a top or an underside, which addSolids() can't find.
void addWalledIn(const RiverGrid &grid, const PlacedModel &placed, const Surface &surface,
                 std::span<const char> wanted, std::vector<Solid> &solids)
{
    constexpr float Step = 0.1f; // metres between the heights at which the model is cut
    std::vector<Triangle> walls;
    std::array<float, 3> least, most;
    least.fill(std::numeric_limits<float>::infinity());
    most.fill(-std::numeric_limits<float>::infinity());
    for (const Model::Part &part : placed.model->parts) {
        if (canHaveHoles(placed.model->materials[part.material]))
            continue;
        for (std::size_t i = 0; i + 2 < part.corners.size(); i += 3) {
            Triangle &corners = walls.emplace_back();
            for (std::size_t k = 0; k < 3; ++k) {
                corners[k] = placed.placement.apply(part.vertices[part.corners[i + k]].position);
                for (std::size_t axis = 0; axis < 3; ++axis) {
                    least[axis] = std::min(least[axis], corners[k][axis]);
                    most[axis] = std::max(most[axis], corners[k][axis]);
                }
            }
        }
    }
    // The cells whose middles are in the model's box.
    const auto firstAfter = [&grid](float place, float start, std::uint32_t count) {
        return long(std::clamp(std::ceil((place - start) / grid.cellSize - 0.5f), 0.0f, float(count)));
    };
    if (walls.empty())
        return;
    const long firstColumn = firstAfter(least[0], grid.x, grid.columns);
    const long firstRow = firstAfter(least[2], grid.z, grid.rows);
    const long columns = firstAfter(most[0], grid.x, grid.columns) - firstColumn;
    const long rows = firstAfter(most[2], grid.z, grid.rows) - firstRow;
    if (columns <= 0 || rows <= 0)
        return;
    const auto middle = [&grid](long cell, float start) {
        return start + (float(cell) + 0.5f) * grid.cellSize;
    };
    std::map<long, std::vector<std::pair<long, float>>> cuts; // the box's cells and their levels, by height
    for (long row = 0; row < rows; ++row) {
        for (long column = 0; column < columns; ++column) {
            const auto c = std::uint32_t(firstColumn + column), r = std::uint32_t(firstRow + row);
            const float level = surface.levels[std::size_t(r / surface.finer) * (grid.columns / surface.finer)
                                               + c / surface.finer];
            if (level >= least[1] && level <= most[1] && (wanted.empty() || wanted[grid.index(c, r)]))
                cuts[std::lround(level / Step)].push_back({row * columns + column, level});
        }
    }
    for (const auto &[steps, cells] : cuts) {
        const float height = float(steps) * Step;
        // How many more walls face away from the cell than towards it, to the east, west, north and
        // south of it. Inside of something it's more on every side.
        std::vector<std::array<int, 4>> facing(std::size_t(columns) * std::size_t(rows));
        for (const Triangle &corners : walls) {
            const auto &[a, b, c] = corners;
            std::array<std::array<float, 3>, 2> ends;
            std::size_t found = 0;
            for (std::size_t k = 0; k < 3; ++k) {
                const std::array<float, 3> *from = &corners[k];
                const std::array<float, 3> *to = &corners[(k + 1) % 3];
                if (((*from)[1] > height) == ((*to)[1] > height))
                    continue;
                if (*to < *from) // the same place for both triangles at this edge
                    std::swap(from, to);
                const float share = (height - (*from)[1]) / ((*to)[1] - (*from)[1]);
                for (std::size_t axis = 0; axis < 3; ++axis)
                    ends[found][axis] = std::lerp((*from)[axis], (*to)[axis], share);
                ++found;
            }
            if (found != 2)
                continue;
            const std::array<double, 2> normal{ // to the east and to the north
                (double(b[1]) - a[1]) * (double(c[2]) - a[2]) - (double(b[2]) - a[2]) * (double(c[1]) - a[1]),
                (double(b[0]) - a[0]) * (double(c[1]) - a[1]) - (double(b[1]) - a[1]) * (double(c[0]) - a[0])};
            // Along the rows, and then along the columns.
            for (std::size_t way = 0; way < 2; ++way) {
                if (normal[way] == 0)
                    continue;
                const int sign = normal[way] > 0 ? 1 : -1;
                const std::size_t along = way == 0 ? 0 : 2, across = 2 - along;
                const long lines = way == 0 ? rows : columns, places = way == 0 ? columns : rows;
                const float lineStart = way == 0 ? grid.z : grid.x, placeStart = way == 0 ? grid.x : grid.z;
                const long firstLine = way == 0 ? firstRow : firstColumn;
                const long firstPlace = way == 0 ? firstColumn : firstRow;
                for (long line = 0; line < lines; ++line) {
                    const float at = middle(firstLine + line, lineStart);
                    if ((ends[0][across] > at) == (ends[1][across] > at))
                        continue;
                    const float wall = std::lerp(ends[0][along], ends[1][along],
                                                 (at - ends[0][across]) / (ends[1][across] - ends[0][across]));
                    for (long place = 0; place < places; ++place) {
                        const long cell = way == 0 ? line * columns + place : place * columns + line;
                        const bool isPast = wall > middle(firstPlace + place, placeStart);
                        facing[std::size_t(cell)][way * 2 + (isPast ? 0 : 1)] += isPast ? sign : -sign;
                    }
                }
            }
        }
        for (const auto &[cell, level] : cells) {
            if (std::ranges::all_of(facing[std::size_t(cell)], [](int more) { return more > 0; }))
                solids.push_back({grid.index(std::uint32_t(firstColumn + cell % columns),
                                             std::uint32_t(firstRow + cell / columns)),
                                  level, level});
        }
    }
}

// The solid stretches of all of them over the grid's cells, in each cell from the bottom up. Only
// over those that are wanted, see addCrossings(). With the water's surface also what has only walls.
std::vector<Solid> findSolids(const RiverGrid &grid, std::span<const PlacedModel> statics,
                              std::span<const char> wanted = {}, const Surface &surface = {})
{
    const float endX = grid.x + float(grid.columns) * grid.cellSize;
    const float endZ = grid.z + float(grid.rows) * grid.cellSize;
    std::unordered_map<const Model *, float> reaches; // of each model from its origin
    std::vector<Solid> solids;
    for (const PlacedModel &placed : statics) {
        if (!placed.model)
            continue;
        const auto [found, isNew] = reaches.try_emplace(placed.model, 0.0f);
        if (isNew) {
            for (const Model::Part &part : placed.model->parts) {
                for (const Model::Vertex &vertex : part.vertices) {
                    const auto &[x, y, z] = vertex.position;
                    found->second = std::max(found->second, std::hypot(x, y, z));
                }
            }
        }
        // No point goes farther than its distance times the lengths of all three axes.
        float stretch = 0;
        for (const auto &axis : placed.placement.axes)
            stretch += std::hypot(axis[0], axis[1], axis[2]);
        const float reach = found->second * stretch;
        const auto &[x, y, z] = placed.placement.origin;
        if (x + reach < grid.x || x - reach > endX || z + reach < grid.z || z - reach > endZ)
            continue;
        addSolids(grid, placed, false, wanted, solids);
        addSolids(grid, placed, true, wanted, solids);
        if (!surface.levels.empty())
            addWalledIn(grid, placed, surface, wanted, solids);
    }
    std::ranges::sort(solids, [](const Solid &a, const Solid &b) {
        return std::tuple(a.cell, a.bottom) < std::tuple(b.cell, b.bottom);
    });
    return solids;
}

// Raises the ground to the top of what stands on it, and of what rests on that.
void raiseGround(RiverGrid &grid, std::span<const PlacedModel> statics)
{
    for (const Solid &solid : findSolids(grid, statics)) {
        float &ground = grid.ground[solid.cell];
        if (solid.bottom <= ground)
            ground = std::max(ground, solid.top);
    }
}

// Finds what stands out of the water without being the cell's ground: what is between the middles of
// cells that are wider than Thin, and what only dips into the water, such as the pillars of a bridge
// that end below its surface. By cells that are no wider than Thin, over the same box.
void findObstructions(RiverGrid &grid, const PlayfieldGround &ground,
                      std::span<const PlacedModel> statics)
{
    if (statics.empty())
        return;
    const auto finer = std::uint32_t(std::ceil(grid.cellSize / Thin));
    RiverGrid fine;
    fine.x = grid.x;
    fine.z = grid.z;
    fine.cellSize = grid.cellSize / float(finer);
    fine.columns = grid.columns * finer;
    fine.rows = grid.rows * finer;
    fine.ground.resize(std::size_t(fine.columns) * fine.rows);
    for (std::uint32_t row = 0; row < fine.rows; ++row) {
        for (std::uint32_t column = 0; column < fine.columns; ++column)
            fine.ground[fine.index(column, row)] =
                    groundHeightAt(ground, fine.x + (float(column) + 0.5f) * fine.cellSize,
                                   fine.z + (float(row) + 0.5f) * fine.cellSize);
    }
    const float share = 1 / float(finer * finer);
    const std::vector<Solid> solids = findSolids(fine, statics, {}, {grid.refilled, finer});
    for (std::size_t i = 0; i < solids.size();) {
        const std::size_t part = solids[i].cell;
        const std::size_t cell = grid.index(std::uint32_t(part % fine.columns) / finer,
                                            std::uint32_t(part / fine.columns) / finer);
        const float level = grid.refilled[cell]; // no number where it has none, and then no less
        bool standsOut = false;
        for (; i < solids.size() && solids[i].cell == part; ++i)
            standsOut = standsOut || (solids[i].bottom <= level && solids[i].top >= level);
        if (standsOut && fine.ground[part] < level)
            grid.obstructed[cell] = std::min(grid.obstructed[cell] + share, MostObstructed);
    }
}

// Finds how near the parts of the cells are to what stands in the water, by its shape at the surface.
// What joins the shore, such as the walls of a channel, is left out: the current runs along it. Levels
// has that of the body's planes in each cell, whatever stands there; no number where it has none.
void findStanding(RiverGrid &grid, std::span<const float> levels, const PlayfieldGround &ground,
                  std::span<const PlacedModel> statics)
{
    constexpr std::uint32_t Parts = RiverGrid::Parts;
    constexpr float Reach = RiverGrid::StandingReach;
    RiverGrid fine;
    fine.x = grid.x;
    fine.z = grid.z;
    fine.cellSize = grid.cellSize / float(Parts);
    fine.columns = grid.columns * Parts;
    fine.rows = grid.rows * Parts;
    const std::size_t count = std::size_t(fine.columns) * fine.rows;
    std::vector<char> wanted;
    for (std::size_t cell = 0; cell < grid.ground.size(); ++cell) {
        if (!(grid.obstructed[cell] > 0 || grid.ground[cell] >= levels[cell]))
            continue;
        wanted.resize(count, 0);
        const auto column = std::uint32_t(cell % grid.columns), row = std::uint32_t(cell / grid.columns);
        for (std::uint32_t part = 0; part < Parts * Parts; ++part)
            wanted[fine.index(column * Parts + part % Parts, row * Parts + part / Parts)] = 1;
    }
    if (wanted.empty())
        return;

    const auto levelOf = [&](std::uint32_t column, std::uint32_t row) {
        return levels[grid.index(column / Parts, row / Parts)];
    };
    const auto isWet = [&](std::uint32_t column, std::uint32_t row) {
        return groundHeightAt(ground, fine.x + (float(column) + 0.5f) * fine.cellSize,
                              fine.z + (float(row) + 0.5f) * fine.cellSize)
                < levelOf(column, row);
    };
    enum : char { Water, Stands, Seen };
    std::vector<char> parts(count, Water);
    std::vector<std::size_t> standing;
    for (const Solid &solid : findSolids(fine, statics, wanted, {levels, Parts})) {
        const auto column = std::uint32_t(solid.cell % fine.columns);
        const auto row = std::uint32_t(solid.cell / fine.columns);
        const float level = levelOf(column, row);
        if (parts[solid.cell] == Water && solid.bottom <= level && solid.top >= level
            && isWet(column, row)) {
            parts[solid.cell] = Stands;
            standing.push_back(solid.cell);
        }
    }
    const auto around = long(std::ceil(Reach / fine.cellSize));
    std::vector<std::size_t> together, edge;
    for (const std::size_t first : standing) {
        if (parts[first] == Seen)
            continue;
        // All that hangs together with it.
        bool joinsShore = false;
        together.assign(1, first);
        edge.clear();
        parts[first] = Seen;
        for (std::size_t next = 0; next < together.size(); ++next) {
            const auto column = std::uint32_t(together[next] % fine.columns);
            const auto row = std::uint32_t(together[next] / fine.columns);
            if (column == 0 || row == 0 || column + 1 == fine.columns || row + 1 == fine.rows) {
                joinsShore = true;
                continue;
            }
            bool isEdge = false;
            for (const auto &[c, r] : {std::pair(column - 1, row), std::pair(column + 1, row),
                                       std::pair(column, row - 1), std::pair(column, row + 1)}) {
                const std::size_t beside = fine.index(c, r);
                if (parts[beside] == Stands) {
                    parts[beside] = Seen;
                    together.push_back(beside);
                } else if (parts[beside] == Water) {
                    isEdge = true;
                    joinsShore = joinsShore || !isWet(c, r);
                }
            }
            if (isEdge)
                edge.push_back(together[next]);
        }
        if (joinsShore)
            continue;
        grid.standing.resize(count, 0);
        for (const std::size_t part : together)
            grid.standing[part] = 255;
        for (const std::size_t part : edge) {
            const long column = long(part % fine.columns), row = long(part / fine.columns);
            for (long r = std::max(row - around, 0l); r <= std::min(row + around, long(fine.rows) - 1); ++r) {
                for (long c = std::max(column - around, 0l);
                     c <= std::min(column + around, long(fine.columns) - 1); ++c) {
                    const float away = std::hypot(float(c - column), float(r - row)) * fine.cellSize;
                    const float near = std::max(1 - away / Reach, 0.0f);
                    std::uint8_t &value = grid.standing[fine.index(std::uint32_t(c), std::uint32_t(r))];
                    value = std::max(value, std::uint8_t(std::lround(near * 255)));
                }
            }
        }
    }
}

void leadLake(RiverGrid &grid, std::span<const std::size_t> ends);

} // namespace

std::vector<RiverGrid> findRiverGrids(const RiverNetwork &network,
                                      std::span<const WaterBody> bodies,
                                      const PlayfieldGround &ground, float cellSize,
                                      std::span<const PlacedModel> statics,
                                      std::span<const FallGuide> falls)
{
    return findRiverGrids(network, bodies, ground, std::vector<float>(bodies.size(), cellSize),
                          statics, falls);
}

std::vector<RiverGrid> findRiverGrids(const RiverNetwork &network,
                                      std::span<const WaterBody> bodies,
                                      const PlayfieldGround &ground,
                                      std::span<const float> cellSizes,
                                      std::span<const PlacedModel> statics,
                                      std::span<const FallGuide> falls)
{
    std::vector<RiverGrid> grids;
    const float step = ground.cellSize;
    const std::size_t points = std::size_t(ground.gridWidth) * ground.gridHeight;
    // The highest water at each of the ground's points, and the highest of any other body there.
    struct Highest
    {
        float level = None;
        std::size_t body = 0;
        float next = None;
    };
    std::vector<Highest> highest(points);
    for (std::size_t b = 0; b < bodies.size(); ++b) {
        for (std::size_t i = 0; i < bodies[b].points.size(); ++i) {
            Highest &here = highest[bodies[b].points[i]];
            const float level = bodies[b].levels[i];
            if (!(level <= here.level))
                here = {level, b, here.level};
            else if (!(level <= here.next))
                here.next = level;
        }
    }
    for (std::size_t b = 0; b < bodies.size(); ++b) {
        const WaterBody &body = bodies[b];
        const float cellSize = cellSizes[b];
        std::vector<const RiverPath *> reaches;
        for (const RiverPath &reach : network.reaches) {
            if (reach.body == b && !reach.points.empty())
                reaches.push_back(&reach);
        }

        // The body's level at each of the ground's points that its water is over.
        std::vector<float> levelOf(points, None);
        for (std::size_t i = 0; i < body.points.size(); ++i)
            levelOf[body.points[i]] = body.levels[i];

        // The box is around the wet points between the banks of a reach, which are its channel, and
        // those of the lake near its head.
        std::vector<char> channel(points, 0);
        std::vector<std::array<float, 2>> ways(points); // of the reaches there, added up
        std::vector<float> speeds(points); // that those state, the fastest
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
            if (hasHead) {
                const RiverPath::Point &head = reach->points.front();
                for (const std::uint32_t point : body.points) {
                    const float x = float(point % ground.gridWidth) * step;
                    const float z = float(point / ground.gridWidth) * step;
                    if (std::hypot(x - head.x, z - head.z) <= LakeReach)
                        include(x, z);
                }
            }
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
                        const std::size_t place = std::size_t(row) * ground.gridWidth + column;
                        if (std::isnan(levelOf[place]))
                            continue;
                        const float dx = float(column) * step - point.x;
                        const float dz = float(row) * step - point.z;
                        const float along = dx * point.way[0] + dz * point.way[1];
                        const float across = -dx * point.way[1] + dz * point.way[0];
                        if (std::abs(along) > 0.75f * step || across > point.left + step
                            || across < -point.right - step)
                            continue;
                        channel[place] = 1;
                        speeds[place] = std::max(speeds[place], reach->speed);
                        ways[place][0] += point.way[0];
                        ways[place][1] += point.way[1];
                        include(float(column) * step, float(row) * step);
                    }
                }
            }
        }

        // Where the water leaves: the points of each spill that a reach ends at, with the level it
        // leaves at: that of the water it runs into there, or an outlet at a drop. And how fast.
        struct Leaving
        {
            float level = 0;
            float speed = 0;
        };
        std::unordered_map<std::uint32_t, Leaving> leaves;
        for (const RiverPath *reach : reaches) {
            // At the playfield's edge it runs on at its own level: nothing drops there.
            for (const std::size_t index : reach->edge) {
                const std::uint32_t point = body.points[index];
                leaves[point] = {body.levels[index], 0};
                include(float(point % ground.gridWidth) * step,
                        float(point / ground.gridWidth) * step);
            }
            if (!reach->spill)
                continue;
            const float level = reach->end == RiverPath::End::Level && reach->into
                    ? bodies[*reach->into].level
                    : ShallowWater::Outlet;
            for (const std::uint32_t point : body.spills[*reach->spill]) {
                leaves[point] = {level, reach->leaves};
                include(float(point % ground.gridWidth) * step,
                        float(point / ground.gridWidth) * step);
            }
        }
        // Where falls land in the body beyond that, the water around them, as far as they stir it.
        const float riversX[]{lowestX, highestX}, riversZ[]{lowestZ, highestZ};
        const auto placeOf = [&](std::uint32_t point) {
            return std::array{float(point % ground.gridWidth) * step,
                              float(point / ground.gridWidth) * step};
        };
        for (const FallGuide &fall : falls) {
            std::vector<std::array<float, 2>> landing;
            for (std::size_t i = 0; i < body.points.size(); ++i) {
                const auto [x, z] = placeOf(body.points[i]);
                if (landsAt(fall, x, z, body.levels[i])
                    && !(x >= riversX[0] && x <= riversX[1] && z >= riversZ[0] && z <= riversZ[1]))
                    landing.push_back({x, z});
            }
            if (landing.empty())
                continue;
            const std::array<float, 2> foot = landing[landing.size() / 2];
            for (const std::uint32_t point : body.points) {
                const auto [x, z] = placeOf(point);
                if (std::hypot(x - foot[0], z - foot[1]) <= LakeReach)
                    include(x, z);
            }
        }
        if (lowestX > highestX)
            continue;

        RiverGrid grid;
        grid.body = b;
        grid.isClosed = reaches.empty();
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
        grid.refilled.assign(count, None);
        grid.runs.assign(count, 0);
        grid.ways.resize(count);
        grid.speeds.assign(count, 0);
        grid.poured.assign(count, 0);
        grid.striking.assign(count, 0);
        grid.obstructed.assign(count, 0);
        // The body's level between the points of the ground around a place that it has water at. The
        // nearest point's alone would go down a sloping surface in steps as wide as the ground's cells.
        const auto levelAt = [&](float x, float z) {
            const auto column = std::uint32_t(x / step), row = std::uint32_t(z / step);
            const float east = x / step - float(column), north = z / step - float(row);
            float sum = 0, shares = 0;
            for (const auto &[dc, dr, share] : {std::tuple(0u, 0u, (1 - east) * (1 - north)),
                                                std::tuple(1u, 0u, east * (1 - north)),
                                                std::tuple(0u, 1u, (1 - east) * north),
                                                std::tuple(1u, 1u, east * north)}) {
                const std::size_t point = std::size_t(row + dr) * ground.gridWidth + column + dc;
                if (point >= points || std::isnan(levelOf[point]))
                    continue;
                sum += levelOf[point] * share;
                shares += share;
            }
            return sum / shares;
        };
        // The way that the river takes, between those points.
        const auto wayAt = [&](float x, float z) {
            const auto column = std::uint32_t(x / step), row = std::uint32_t(z / step);
            const float east = x / step - float(column), north = z / step - float(row);
            std::array<float, 2> sum{};
            for (const auto &[dc, dr, share] : {std::tuple(0u, 0u, (1 - east) * (1 - north)),
                                                std::tuple(1u, 0u, east * (1 - north)),
                                                std::tuple(0u, 1u, (1 - east) * north),
                                                std::tuple(1u, 1u, east * north)}) {
                const std::size_t point = std::size_t(row + dr) * ground.gridWidth + column + dc;
                if (point >= points)
                    continue;
                const float length = std::hypot(ways[point][0], ways[point][1]);
                if (length < 0.1f)
                    continue; // none, or two that run against each other
                for (std::size_t axis = 0; axis < 2; ++axis)
                    sum[axis] += ways[point][axis] / length * share;
            }
            return sum;
        };
        for (std::uint32_t row = 0; row < grid.rows; ++row) {
            for (std::uint32_t column = 0; column < grid.columns; ++column) {
                grid.ground[grid.index(column, row)] =
                        groundHeightAt(ground, grid.x + (float(column) + 0.5f) * cellSize,
                                       grid.z + (float(row) + 0.5f) * cellSize);
            }
        }
        raiseGround(grid, statics);
        std::vector<std::size_t> ends; // the cells where the water leaves
        std::vector<float> planes(count, None); // the body's level in each cell, whatever stands there
        for (std::uint32_t row = 0; row < grid.rows; ++row) {
            for (std::uint32_t column = 0; column < grid.columns; ++column) {
                const float x = grid.x + (float(column) + 0.5f) * cellSize;
                const float z = grid.z + (float(row) + 0.5f) * cellSize;
                const std::size_t cell = grid.index(column, row);
                const float height = grid.ground[cell];
                const std::uint32_t point = nearestPoint(ground, x, z);
                if (const auto left = leaves.find(point); left != leaves.end()) {
                    const auto &[level, speed] = left->second;
                    grid.held[cell] = level == ShallowWater::Outlet ? level : std::max(level, height);
                    grid.speeds[cell] = speed;
                    if (level > height)
                        grid.levels[cell] = level;
                    ends.push_back(cell);
                    continue;
                }
                if (grid.isClosed && std::isnan(levelOf[point])) {
                    // A lake with no way out stays inside its shores, also where the ground beside it
                    // is lower: the game has some like that.
                    grid.ground[cell] = std::max(height, body.highest + ShoreRise);
                    continue;
                }
                if (std::isnan(levelOf[point])) {
                    // Another body's water is not this grid's to run: it's kept as it is.
                    const float other = highest[point].body == b ? highest[point].next
                                                                 : highest[point].level;
                    const bool atEdge = row == 0 || column == 0 || row + 1 == grid.rows
                            || column + 1 == grid.columns;
                    // What has run over the banks as far as the edge runs on, out of the grid; but
                    // not beside the body's own water, which goes on past the edge.
                    const bool runsOut = atEdge && !(other > height) && std::isnan(levelAt(x, z));
                    if (other > body.highest + Higher || runsOut) {
                        grid.held[cell] = height;
                    } else if (other > height) {
                        grid.held[cell] = other;
                        grid.levels[cell] = other;
                    }
                    continue;
                }
                const float level = levelAt(x, z);
                planes[cell] = level;
                if (level > height) {
                    grid.levels[cell] = level;
                    grid.refilled[cell] = level;
                    grid.runs[cell] = !leaves.empty() && channel[point];
                    if (grid.runs[cell]) {
                        grid.ways[cell] = wayAt(x, z);
                        grid.speeds[cell] = speeds[point];
                    }
                    if (row == 0 || column == 0 || row + 1 == grid.rows || column + 1 == grid.columns)
                        grid.cuts.push_back({x, z});
                }
            }
        }
        leadLake(grid, ends);
        findObstructions(grid, ground, statics);
        if (!statics.empty())
            findStanding(grid, planes, ground, statics);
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
            if (!std::isnan(grid.refilled[cell]))
                water.refill(column, row, grid.refilled[cell], grid.runs[cell]);
            water.lead(column, row, grid.ways[cell], grid.speeds[cell]);
            water.pour(column, row, grid.poured[cell], grid.striking[cell]);
            water.obstruct(column, row, grid.obstructed[cell]);
        }
    }
    return water;
}

namespace {

constexpr float Unreached = std::numeric_limits<float>::infinity();

// How deep the body's own free water is in a cell; 0 for any other.
float freeDepthOf(const RiverGrid &grid, std::size_t cell)
{
    return std::isnan(grid.refilled[cell]) || !std::isnan(grid.held[cell])
            ? 0.0f
            : std::max(grid.refilled[cell] - grid.ground[cell], 0.0f);
}

void visitAround(const RiverGrid &grid, std::size_t cell, const auto &visit)
{
    const auto columns = std::ptrdiff_t(grid.columns), rows = std::ptrdiff_t(grid.rows);
    const auto column = std::ptrdiff_t(cell) % columns, row = std::ptrdiff_t(cell) / columns;
    for (std::ptrdiff_t r = std::max<std::ptrdiff_t>(row - 1, 0); r <= std::min(row + 1, rows - 1); ++r) {
        for (std::ptrdiff_t c = std::max<std::ptrdiff_t>(column - 1, 0);
             c <= std::min(column + 1, columns - 1); ++c) {
            if (r != row || c != column)
                visit(std::size_t(r * columns + c), float(c - column), float(r - row));
        }
    }
}

// How far each cell is from the nearest of the ends through the water, in cells.
std::vector<float> distancesTo(const RiverGrid &grid, std::span<const std::size_t> ends)
{
    std::vector<float> distance(grid.ground.size(), Unreached);
    using Reached = std::pair<float, std::size_t>;
    std::priority_queue<Reached, std::vector<Reached>, std::greater<>> next;
    for (const std::size_t cell : ends) {
        distance[cell] = 0;
        next.emplace(0.0f, cell);
    }
    while (!next.empty()) {
        const auto [far, cell] = next.top();
        next.pop();
        if (far > distance[cell])
            continue;
        visitAround(grid, cell, [&](std::size_t beside, float dc, float dr) {
            const float farther = far + std::hypot(dc, dr);
            if (freeDepthOf(grid, beside) > 0 && farther < distance[beside]) {
                distance[beside] = farther;
                next.emplace(farther, beside);
            }
        });
    }
    return distance;
}

// The way from a cell to where that is less, of length 1; none if it's the same all around.
std::array<float, 2> wayDown(const RiverGrid &grid, std::span<const float> distance, std::size_t cell)
{
    std::array<float, 2> way{};
    visitAround(grid, cell, [&](std::size_t beside, float dc, float dr) {
        if (distance[beside] == Unreached)
            return;
        const float nearer = distance[cell] - distance[beside];
        way[0] += dc * nearer;
        way[1] += dr * nearer;
    });
    const float length = std::hypot(way[0], way[1]);
    return length > 0 ? std::array{way[0] / length, way[1] / length} : std::array<float, 2>{};
}

// Has the lake at a river's head drift to where its water leaves, by the shortest way through it: to
// the nearest fall, if there are some. Refilling keeps it full. The river's channel has its own ways.
// Where less leaves than usual, the lake drifts the slower for it.
void leadLake(RiverGrid &grid, std::span<const std::size_t> ends)
{
    const float usual = ShallowWater::Settings().runsAt;
    float speed = 0;
    for (const std::size_t cell : ends)
        speed = std::max(speed, grid.speeds[cell] > 0 ? grid.speeds[cell] : usual);
    speed = std::min(speed, usual);
    const std::vector<float> distance = distancesTo(grid, ends);
    for (std::size_t cell = 0; cell < distance.size(); ++cell) {
        if (!(distance[cell] > 0 && distance[cell] < Unreached) || grid.runs[cell])
            continue;
        const std::array<float, 2> way = wayDown(grid, distance, cell);
        grid.ways[cell] = {way[0] * LakeDrifts, way[1] * LakeDrifts};
        grid.speeds[cell] = speed;
    }
}

} // namespace

void leadToOutlets(RiverGrid &grid, std::span<const std::size_t> cells, double discharge)
{
    std::vector<std::size_t> outlets;
    for (std::size_t cell = 0; cell < grid.held.size(); ++cell) {
        if (grid.held[cell] == ShallowWater::Outlet)
            outlets.push_back(cell);
    }
    const std::vector<float> distance = distancesTo(grid, outlets);
    float farthest = 0;
    for (const std::size_t cell : cells) {
        if (distance[cell] < Unreached)
            farthest = std::max(farthest, distance[cell]);
    }
    // The water's whole section at each distance on the way.
    constexpr float Band = 2; // cells
    std::vector<double> sections(std::size_t(farthest / Band) + 1); // square metres
    for (std::size_t cell = 0; cell < distance.size(); ++cell) {
        if (distance[cell] > 0 && distance[cell] <= farthest)
            sections[std::size_t(distance[cell] / Band)] += double(freeDepthOf(grid, cell)) * grid.cellSize / Band;
    }
    const double most = ShallowWater::Settings().runsAt;
    for (std::size_t cell = 0; cell < distance.size(); ++cell) {
        if (!(distance[cell] > 0 && distance[cell] <= farthest))
            continue;
        const double section = sections[std::size_t(distance[cell] / Band)];
        const auto part = float(std::min(discharge / std::max(section * most, 1e-6), 1.0));
        // Not in a channel, nor slower than a lake drifts by itself.
        const float has = std::hypot(grid.ways[cell][0], grid.ways[cell][1]);
        if (has > LakeDrifts * 1.01f || has >= part)
            continue;
        const std::array<float, 2> way = wayDown(grid, distance, cell);
        grid.ways[cell] = {way[0] * part, way[1] * part};
    }
}

float shownAt(const RiverGrid &grid, float x, float z)
{
    float nearest = Fades;
    for (const auto &[cutX, cutZ] : grid.cuts)
        nearest = std::min(nearest, std::hypot(cutX - x, cutZ - z));
    // The nearest water beyond the edge is up to a cell of the ground away from the cut.
    const float share = std::clamp((nearest - grid.cellSize) / (Fades - grid.cellSize), 0.0f, 1.0f);
    return share * share * (3 - 2 * share);
}

void setLevels(RiverGrid &grid, std::span<const ShallowWater::Cell> water)
{
    for (std::size_t cell = 0; cell < grid.levels.size() && cell < water.size(); ++cell)
        grid.levels[cell] = ShallowWater::isDry(water[cell].depth)
                ? std::numeric_limits<float>::quiet_NaN()
                : grid.ground[cell] + water[cell].depth;
}

RiverAtlas placeRivers(std::span<const RiverGrid> grids)
{
    // Texels. RiverGrid::standing has a picture that is Parts times as wide, and any graphics card can
    // have one of 16384.
    constexpr std::uint32_t Widest = 16384 / RiverGrid::Parts;
    RiverAtlas atlas;
    std::uint32_t column = 0, row = 0, next = 0; // next is the first row below those placed
    for (const RiverGrid &grid : grids) {
        const std::uint32_t width = grid.columns + 2; // its corners, and one that is free
        if (column > 0 && column + width > Widest) {
            column = 0;
            row = next;
        }
        atlas.places.push_back({column, row});
        column += width;
        next = std::max(next, row + grid.rows + 2);
        atlas.width = std::max(atlas.width, column);
        atlas.height = std::max(atlas.height, next);
    }
    return atlas;
}

} // namespace neweden

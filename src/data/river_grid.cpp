// SPDX-License-Identifier: GPL-3.0-only
#include "river_grid.h"

#include "model.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace neweden {

namespace {

constexpr float None = std::numeric_limits<float>::quiet_NaN();
constexpr float Margin = 2; // of the ground's cells, around the waterways

constexpr float LakeReach = 80; // metres that a grid goes into the lake at the head of a river
constexpr float Higher = 0.5f; // metres above a body from which another's water is not beside it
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

void addCrossings(const RiverGrid &grid, const Triangle &corners, std::vector<Crossing> &crossings)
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
               std::vector<Solid> &solids)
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
            addCrossings(grid, corners, crossings);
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
            if (inside > 0 && !withHoles)
                solids.push_back({crossing.cell, -std::numeric_limits<float>::infinity(), top});
            inside = 0;
        }
    }
}

// Raises the ground to the top of what stands on it, and of what rests on that.
void raiseGround(RiverGrid &grid, std::span<const PlacedModel> statics)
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
        addSolids(grid, placed, false, solids);
        addSolids(grid, placed, true, solids);
    }
    std::ranges::sort(solids, [](const Solid &a, const Solid &b) {
        return std::tuple(a.cell, a.bottom) < std::tuple(b.cell, b.bottom);
    });
    for (const Solid &solid : solids) {
        float &ground = grid.ground[solid.cell];
        if (solid.bottom <= ground)
            ground = std::max(ground, solid.top);
    }
}

} // namespace

std::vector<RiverGrid> findRiverGrids(const RiverNetwork &network,
                                      std::span<const WaterBody> bodies,
                                      const PlayfieldGround &ground, float cellSize,
                                      std::span<const PlacedModel> statics)
{
    return findRiverGrids(network, bodies, ground, std::vector<float>(bodies.size(), cellSize),
                          statics);
}

std::vector<RiverGrid> findRiverGrids(const RiverNetwork &network,
                                      std::span<const WaterBody> bodies,
                                      const PlayfieldGround &ground,
                                      std::span<const float> cellSizes,
                                      std::span<const PlacedModel> statics)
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
        if (reaches.empty())
            continue;

        // The body's level at each of the ground's points that its water is over.
        std::vector<float> levelOf(points, None);
        for (std::size_t i = 0; i < body.points.size(); ++i)
            levelOf[body.points[i]] = body.levels[i];

        // The box is around the wet points between the banks of a reach, which are its channel, and
        // those of the lake near its head.
        std::vector<char> channel(points, 0);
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
                        include(float(column) * step, float(row) * step);
                    }
                }
            }
        }

        // Where the water leaves: the points of each spill that a reach ends at, with the level it
        // leaves at: that of the water it runs into there, or an outlet at a drop.
        std::unordered_map<std::uint32_t, float> leaves;
        for (const RiverPath *reach : reaches) {
            if (!reach->spill)
                continue;
            const float level = reach->end == RiverPath::End::Level && reach->into
                    ? bodies[*reach->into].level
                    : ShallowWater::Outlet;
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
        grid.refilled.assign(count, None);
        grid.runs.assign(count, 0);
        grid.poured.assign(count, 0);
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
        for (std::uint32_t row = 0; row < grid.rows; ++row) {
            for (std::uint32_t column = 0; column < grid.columns; ++column) {
                grid.ground[grid.index(column, row)] =
                        groundHeightAt(ground, grid.x + (float(column) + 0.5f) * cellSize,
                                       grid.z + (float(row) + 0.5f) * cellSize);
            }
        }
        raiseGround(grid, statics);
        for (std::uint32_t row = 0; row < grid.rows; ++row) {
            for (std::uint32_t column = 0; column < grid.columns; ++column) {
                const float x = grid.x + (float(column) + 0.5f) * cellSize;
                const float z = grid.z + (float(row) + 0.5f) * cellSize;
                const std::size_t cell = grid.index(column, row);
                const float height = grid.ground[cell];
                const std::uint32_t point = nearestPoint(ground, x, z);
                if (const auto left = leaves.find(point); left != leaves.end()) {
                    const float level = left->second;
                    grid.held[cell] = level == ShallowWater::Outlet ? level : std::max(level, height);
                    if (level > height)
                        grid.levels[cell] = level;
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
                if (level > height) {
                    grid.levels[cell] = level;
                    grid.refilled[cell] = level;
                    grid.runs[cell] = !leaves.empty() && channel[point];
                    if (row == 0 || column == 0 || row + 1 == grid.rows || column + 1 == grid.columns)
                        grid.cuts.push_back({x, z});
                }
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
            if (!std::isnan(grid.refilled[cell]))
                water.refill(column, row, grid.refilled[cell], grid.runs[cell]);
            water.pour(column, row, grid.poured[cell]);
        }
    }
    return water;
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
    constexpr std::uint32_t Widest = 8192; // texels; every graphics card has pictures twice as wide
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

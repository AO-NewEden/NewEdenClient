// SPDX-License-Identifier: GPL-3.0-only
#include "snow_cover.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace neweden {

namespace {

using Point = std::array<float, 3>;

// The cover is where the blurred volume is half full; a hair more, so that a surface lying exactly
// on a level of the volume's points, where rounding leaves values a hair either side of a half,
// isn't torn into crumbs.
constexpr float Iso = 0.5001f;
constexpr float Lowest = -std::numeric_limits<float>::infinity();

Point minus(const Point &a, const Point &b)
{
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

Point cross(const Point &a, const Point &b)
{
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

float dot(const Point &a, const Point &b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

Point normalized(const Point &a)
{
    const float size = std::hypot(a[0], a[1], a[2]);
    return size > 0 ? Point{a[0] / size, a[1] / size, a[2] / size} : Point{0, 0, 0};
}

bool isSolid(const Model::Material &material)
{
    return material.blend == Model::Blend::None && material.cutoff == 0 && material.opacity >= 1;
}

float smooth(float t)
{
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

// Values at whole-numbered points of space, in blocks of Side by Side by Side, which exist only
// where something was written; elsewhere the value is 0.
class Volume
{
public:
    static constexpr int Side = 8;
    static constexpr int Shift = 3;
    using Block = std::array<float, Side * Side * Side>;
    using Place = std::array<int, 3>;

    static int indexOf(int x, int y, int z) { return (x * Side + y) * Side + z; }

    std::size_t size() const { return m_blocks.size(); }
    const Place &placeOf(std::size_t block) const { return m_places[block]; }
    Block &block(std::size_t block) { return m_blocks[block]; }

    const Block *find(int bi, int bj, int bk) const
    {
        const auto found = m_index.find(keyOf(bi, bj, bk));
        return found == m_index.end() ? nullptr : &m_blocks[found->second];
    }

    std::size_t add(int bi, int bj, int bk)
    {
        const auto [found, added] = m_index.try_emplace(keyOf(bi, bj, bk), m_blocks.size());
        if (added) {
            m_blocks.emplace_back().fill(0);
            m_places.push_back({bi, bj, bk});
        }
        return found->second;
    }

    float &at(int i, int j, int k)
    {
        return m_blocks[add(i >> Shift, j >> Shift, k >> Shift)]
                       [indexOf(i & (Side - 1), j & (Side - 1), k & (Side - 1))];
    }

    // Every block gets its neighbours, so that blurring has room to spread into.
    void grow()
    {
        const std::size_t count = m_places.size();
        for (std::size_t n = 0; n < count; ++n) {
            const Place place = m_places[n];
            for (int di = -1; di <= 1; ++di) {
                for (int dj = -1; dj <= 1; ++dj) {
                    for (int dk = -1; dk <= 1; ++dk)
                        add(place[0] + di, place[1] + dj, place[2] + dk);
                }
            }
        }
    }

    // Blurs along one axis with the kernel, which reaches no further than Side.
    void blur(int axis, const std::vector<float> &kernel)
    {
        const int reach = int(kernel.size() / 2);
        std::vector<Block> result(m_blocks.size());
        for (std::size_t n = 0; n < m_blocks.size(); ++n) {
            Place before = m_places[n];
            Place after = m_places[n];
            --before[axis];
            ++after[axis];
            const Block *const blocks[3] = {find(before[0], before[1], before[2]), &m_blocks[n],
                                            find(after[0], after[1], after[2])};
            for (int x = 0; x < Side; ++x) {
                for (int y = 0; y < Side; ++y) {
                    for (int z = 0; z < Side; ++z) {
                        float sum = 0;
                        for (int d = -reach; d <= reach; ++d) {
                            int local[3] = {x, y, z};
                            local[axis] += d;
                            int which = 1;
                            if (local[axis] < 0) {
                                which = 0;
                                local[axis] += Side;
                            } else if (local[axis] >= Side) {
                                which = 2;
                                local[axis] -= Side;
                            }
                            if (blocks[which])
                                sum += kernel[std::size_t(d + reach)]
                                        * (*blocks[which])[indexOf(local[0], local[1], local[2])];
                        }
                        result[n][indexOf(x, y, z)] = sum;
                    }
                }
            }
        }
        m_blocks = std::move(result);
    }

    // The block's values with one more point on the high side of each axis, from its neighbours.
    std::array<float, (Side + 1) * (Side + 1) * (Side + 1)> padded(std::size_t n) const
    {
        std::array<float, (Side + 1) * (Side + 1) * (Side + 1)> result{};
        const Place &place = m_places[n];
        const Block *blocks[2][2][2];
        for (int a = 0; a < 2; ++a) {
            for (int b = 0; b < 2; ++b) {
                for (int c = 0; c < 2; ++c)
                    blocks[a][b][c] = find(place[0] + a, place[1] + b, place[2] + c);
            }
        }
        for (int x = 0; x <= Side; ++x) {
            for (int y = 0; y <= Side; ++y) {
                for (int z = 0; z <= Side; ++z) {
                    const Block *block = blocks[x / Side][y / Side][z / Side];
                    result[std::size_t((x * (Side + 1) + y) * (Side + 1) + z)] = block
                            ? (*block)[indexOf(x % Side, y % Side, z % Side)]
                            : 0;
                }
            }
        }
        return result;
    }

    static std::int64_t keyOf(int i, int j, int k)
    {
        constexpr std::int64_t Offset = 1 << 20;
        return ((i + Offset) << 42) | ((j + Offset) << 21) | (k + Offset);
    }

private:
    std::unordered_map<std::int64_t, std::size_t> m_index;
    std::vector<Block> m_blocks;
    std::vector<Place> m_places;
};

// What is seen of the model from above, in a grid of columns.
struct Column
{
    float top = Lowest; // the height of the highest surface, along up
    float slope = -1; // from 0 at 45 degrees to 1 at 35 and flatter; -1 if it catches no snow
};

} // namespace

SnowCoverMesh makeSnowCover(const Model &model, std::array<float, 3> up, float metres)
{
    using namespace SnowCover;
    SnowCoverMesh result;
    if (metres <= 0)
        return result;
    up = normalized(up);
    const Point across = normalized(cross(up, std::abs(up[0]) < 0.9f ? Point{1, 0, 0}
                                                                     : Point{0, 0, 1}));
    const Point along = cross(across, up);
    const float cell = Cell / metres; // in model units from here on
    const float depth = Depth / metres;
    const float tie = 0.02f / metres;

    // The solid triangles, as places in the grid across and along, and heights up.
    struct Corner { float a, b, h; };
    std::vector<std::array<Corner, 3>> triangles;
    std::vector<float> slopes;
    float lowA = std::numeric_limits<float>::max();
    float lowB = lowA;
    float highA = -lowA;
    float highB = -lowA;
    for (const Model::Part &part : model.parts) {
        if (part.material >= model.materials.size() || !isSolid(model.materials[part.material]))
            continue;
        const bool bothSides = model.materials[part.material].twoSided;
        for (std::size_t i = 0; i + 2 < part.corners.size(); i += 3) {
            std::array<Corner, 3> triangle;
            std::array<Point, 3> points;
            for (std::size_t k = 0; k < 3; ++k) {
                points[k] = part.vertices[part.corners[i + k]].position;
                triangle[k] = {dot(points[k], across) / cell, dot(points[k], along) / cell,
                               dot(points[k], up)};
                lowA = std::min(lowA, triangle[k].a);
                highA = std::max(highA, triangle[k].a);
                lowB = std::min(lowB, triangle[k].b);
                highB = std::max(highB, triangle[k].b);
            }
            // The front is the side from which the corners run anticlockwise.
            float facing = dot(normalized(cross(minus(points[1], points[0]),
                                                minus(points[2], points[0]))),
                               up);
            if (bothSides)
                facing = std::abs(facing);
            triangles.push_back(triangle);
            slopes.push_back(facing > LeastSlopeCosine
                                     ? smooth((facing - LeastSlopeCosine)
                                              / (FullSlopeCosine - LeastSlopeCosine))
                                     : -1);
        }
    }
    if (triangles.empty())
        return result;

    // The columns, a cell wide, with room around the model for the snow's rounded edges.
    const int margin = int(std::ceil(3 * Softness / Cell)) + 2;
    const float startA = std::floor(lowA) - float(margin);
    const float startB = std::floor(lowB) - float(margin);
    const int width = int(std::ceil(highA - startA)) + margin + 1;
    const int length = int(std::ceil(highB - startB)) + margin + 1;
    if (std::size_t(width) * std::size_t(length) > MostColumns)
        return result;
    std::vector<Column> columns(std::size_t(width) * std::size_t(length));
    const auto columnAt = [&](int i, int k) -> Column * {
        if (i < 0 || k < 0 || i >= width || k >= length)
            return nullptr;
        return &columns[std::size_t(k) * std::size_t(width) + std::size_t(i)];
    };
    for (std::size_t t = 0; t < triangles.size(); ++t) {
        const auto &[c0, c1, c2] = triangles[t];
        const float area = (c1.a - c0.a) * (c2.b - c0.b) - (c2.a - c0.a) * (c1.b - c0.b);
        if (std::abs(area) < 1e-9f)
            continue; // seen edge on from above
        const float least[2] = {std::min({c0.a, c1.a, c2.a}), std::min({c0.b, c1.b, c2.b})};
        const float most[2] = {std::max({c0.a, c1.a, c2.a}), std::max({c0.b, c1.b, c2.b})};
        // Column i's middle is at startA + i + 0.5.
        for (int k = int(std::ceil(least[1] - startB - 0.5f)); k <= int(std::floor(most[1] - startB - 0.5f)); ++k) {
            for (int i = int(std::ceil(least[0] - startA - 0.5f)); i <= int(std::floor(most[0] - startA - 0.5f)); ++i) {
                const float a = startA + float(i) + 0.5f;
                const float b = startB + float(k) + 0.5f;
                const float w1 = ((a - c0.a) * (c2.b - c0.b) - (c2.a - c0.a) * (b - c0.b)) / area;
                const float w2 = ((c1.a - c0.a) * (b - c0.b) - (a - c0.a) * (c1.b - c0.b)) / area;
                const float w0 = 1 - w1 - w2;
                if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f)
                    continue;
                Column *column = columnAt(i, k);
                if (!column)
                    continue;
                const float height = w0 * c0.h + w1 * c1.h + w2 * c2.h;
                if (height > column->top + tie) {
                    *column = {height, slopes[t]};
                } else if (height >= column->top - tie && slopes[t] > column->slope) {
                    column->top = std::max(column->top, height);
                    column->slope = slopes[t];
                }
            }
        }
    }

    // Each patch of joined columns that catch snow, and its level area in square metres.
    std::vector<std::uint32_t> patchOf(columns.size(), UINT32_MAX);
    std::vector<float> patchArea;
    for (std::size_t start = 0; start < columns.size(); ++start) {
        if (patchOf[start] != UINT32_MAX || columns[start].slope <= 0)
            continue;
        const auto patch = std::uint32_t(patchArea.size());
        patchArea.push_back(0);
        std::vector<std::size_t> waiting{start};
        patchOf[start] = patch;
        while (!waiting.empty()) {
            const std::size_t at = waiting.back();
            waiting.pop_back();
            patchArea[patch] += Cell * Cell;
            const int i = int(at % std::size_t(width));
            const int k = int(at / std::size_t(width));
            const int next[4][2] = {{i - 1, k}, {i + 1, k}, {i, k - 1}, {i, k + 1}};
            for (const auto &[ni, nk] : next) {
                const Column *column = columnAt(ni, nk);
                if (!column || column->slope <= 0)
                    continue;
                const std::size_t index = std::size_t(nk) * std::size_t(width) + std::size_t(ni);
                if (patchOf[index] == UINT32_MAX
                    && std::abs(column->top - columns[at].top) <= 1.5f * cell + tie) {
                    patchOf[index] = patch;
                    waiting.push_back(index);
                }
            }
        }
    }

    // The volume of snow: a column over each cell that catches it, as deep as its slope and the
    // size of its patch allow, reaching a little into the surface. Point (i, j, k) is in the
    // middle of column (i, k), at height j cells.
    Volume volume;
    std::vector<float> base(columns.size(), Lowest); // where the snow lies, for the heights
    for (int k = 0; k < length; ++k) {
        for (int i = 0; i < width; ++i) {
            const std::size_t index = std::size_t(k) * std::size_t(width) + std::size_t(i);
            const Column &column = columns[index];
            if (patchOf[index] == UINT32_MAX)
                continue;
            const float area = std::min(1.0f, patchArea[patchOf[index]] / FullArea);
            const float thickness = depth * column.slope * area * (2 - area);
            if (thickness < 0.03f / metres)
                continue;
            base[index] = column.top;
            const float top = column.top + thickness;
            for (int j = int(std::ceil((column.top - Below / metres) / cell));
                 j <= int(std::floor(top / cell)) + 1; ++j) {
                const float value = std::clamp((top - float(j) * cell) / cell + 0.5f, 0.0f, 1.0f);
                if (value > 0) {
                    float &at = volume.at(i, j, k);
                    at = std::max(at, value);
                }
            }
            if (volume.size() > MostBlocks)
                return result;
        }
    }
    if (volume.size() == 0)
        return result;
    volume.grow();
    if (volume.size() > MostBlocks * 2)
        return result;
    const float sigma = Softness / Cell;
    const int reach = int(std::ceil(2.5f * sigma));
    std::vector<float> kernel;
    float total = 0;
    for (int d = -reach; d <= reach; ++d) {
        kernel.push_back(std::exp(-float(d * d) / (2 * sigma * sigma)));
        total += kernel.back();
    }
    for (float &weight : kernel)
        weight /= total;
    for (int axis = 0; axis < 3; ++axis)
        volume.blur(axis, kernel);

    // Where the snow lies near each column, for columns beside the snow too.
    std::vector<float> rows(columns.size(), Lowest);
    for (int k = 0; k < length; ++k) {
        for (int i = 0; i < width; ++i) {
            float &lies = rows[std::size_t(k) * std::size_t(width) + std::size_t(i)];
            for (int d = std::max(0, i - margin); d <= std::min(width - 1, i + margin); ++d)
                lies = std::max(lies, base[std::size_t(k) * std::size_t(width) + std::size_t(d)]);
        }
    }
    std::vector<float> near(columns.size(), Lowest);
    for (int k = 0; k < length; ++k) {
        for (int i = 0; i < width; ++i) {
            float &lies = near[std::size_t(k) * std::size_t(width) + std::size_t(i)];
            for (int d = std::max(0, k - margin); d <= std::min(length - 1, k + margin); ++d)
                lies = std::max(lies, rows[std::size_t(d) * std::size_t(width) + std::size_t(i)]);
        }
    }

    // The surface where the volume is half full, as surface nets: a vertex in each cube of eight
    // points that the surface passes through, and four vertices around each edge it crosses.
    constexpr int Side = Volume::Side;
    constexpr int Padded = Side + 1;
    const auto paddedAt = [](int x, int y, int z) { return std::size_t((x * Padded + y) * Padded + z); };
    std::unordered_map<std::int64_t, std::uint32_t> vertexOf;
    std::vector<Point> places; // in points of the volume
    std::vector<Point> gradients;
    for (std::size_t n = 0; n < volume.size(); ++n) {
        const auto values = volume.padded(n);
        const Volume::Place &place = volume.placeOf(n);
        for (int x = 0; x < Side; ++x) {
            for (int y = 0; y < Side; ++y) {
                for (int z = 0; z < Side; ++z) {
                    float corner[2][2][2];
                    int inside = 0;
                    for (int a = 0; a < 2; ++a) {
                        for (int b = 0; b < 2; ++b) {
                            for (int c = 0; c < 2; ++c) {
                                corner[a][b][c] = values[paddedAt(x + a, y + b, z + c)];
                                inside += corner[a][b][c] > Iso;
                            }
                        }
                    }
                    if (inside == 0 || inside == 8)
                        continue;
                    Point sum{0, 0, 0};
                    int crossings = 0;
                    for (int axis = 0; axis < 3; ++axis) {
                        for (int p = 0; p < 2; ++p) {
                            for (int q = 0; q < 2; ++q) {
                                int from[3];
                                from[axis] = 0;
                                from[(axis + 1) % 3] = p;
                                from[(axis + 2) % 3] = q;
                                int to[3] = {from[0], from[1], from[2]};
                                to[axis] = 1;
                                const float v0 = corner[from[0]][from[1]][from[2]];
                                const float v1 = corner[to[0]][to[1]][to[2]];
                                if ((v0 > Iso) == (v1 > Iso))
                                    continue;
                                const float t = (Iso - v0) / (v1 - v0);
                                Point crossing{float(from[0]), float(from[1]), float(from[2])};
                                crossing[std::size_t(axis)] += t;
                                for (std::size_t d = 0; d < 3; ++d)
                                    sum[d] += crossing[d];
                                ++crossings;
                            }
                        }
                    }
                    Point gradient{0, 0, 0};
                    for (int p = 0; p < 2; ++p) {
                        for (int q = 0; q < 2; ++q) {
                            gradient[0] += corner[1][p][q] - corner[0][p][q];
                            gradient[1] += corner[p][1][q] - corner[p][0][q];
                            gradient[2] += corner[p][q][1] - corner[p][q][0];
                        }
                    }
                    const int i = place[0] * Side + x;
                    const int j = place[1] * Side + y;
                    const int k = place[2] * Side + z;
                    vertexOf[Volume::keyOf(i, j, k)] = std::uint32_t(places.size());
                    places.push_back({float(i) + sum[0] / float(crossings),
                                      float(j) + sum[1] / float(crossings),
                                      float(k) + sum[2] / float(crossings)});
                    gradients.push_back(gradient);
                }
            }
        }
    }

    // In the model's coordinates.
    const auto toModel = [&](const Point &p) {
        const float a = (startA + p[0] + 0.5f) * cell;
        const float b = (startB + p[2] + 0.5f) * cell;
        const float h = p[1] * cell;
        return Point{across[0] * a + up[0] * h + along[0] * b,
                     across[1] * a + up[1] * h + along[1] * b,
                     across[2] * a + up[2] * h + along[2] * b};
    };
    const auto columnOf = [&](const Point &p) -> std::size_t {
        const int i = int(std::lround(p[0]));
        const int k = int(std::lround(p[2]));
        if (i < 0 || k < 0 || i >= width || k >= length)
            return SIZE_MAX;
        return std::size_t(k) * std::size_t(width) + std::size_t(i);
    };
    std::vector<Point> outward(places.size());
    for (std::size_t v = 0; v < places.size(); ++v) {
        const Point &g = gradients[v];
        outward[v] = normalized({-(across[0] * g[0] + up[0] * g[1] + along[0] * g[2]),
                                 -(across[1] * g[0] + up[1] * g[1] + along[1] * g[2]),
                                 -(across[2] * g[0] + up[2] * g[1] + along[2] * g[2])});
    }

    std::vector<std::uint32_t> kept(places.size(), UINT32_MAX);
    const auto keep = [&](std::uint32_t v) {
        if (kept[v] == UINT32_MAX) {
            kept[v] = std::uint32_t(result.positions.size());
            result.positions.push_back(toModel(places[v]));
            result.normals.push_back(outward[v]);
            const std::size_t column = columnOf(places[v]);
            const float lies = column == SIZE_MAX ? Lowest : near[column];
            const float above = lies == Lowest ? 0 : places[v][1] * cell - lies;
            result.heights.push_back(std::max(above, 0.0f) + 0.05f / metres);
        }
        return kept[v];
    };
    const auto addTriangle = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) {
        // Not the underside, which lies in the surface under the snow.
        const Point middle{(places[a][0] + places[b][0] + places[c][0]) / 3,
                           (places[a][1] + places[b][1] + places[c][1]) / 3,
                           (places[a][2] + places[b][2] + places[c][2]) / 3};
        const std::size_t column = columnOf(middle);
        if (column != SIZE_MAX && middle[1] * cell < columns[column].top - tie)
            return;
        const Point pa = toModel(places[a]);
        const Point front = cross(minus(toModel(places[b]), pa), minus(toModel(places[c]), pa));
        const Point out{outward[a][0] + outward[b][0] + outward[c][0],
                        outward[a][1] + outward[b][1] + outward[c][1],
                        outward[a][2] + outward[b][2] + outward[c][2]};
        if (dot(front, out) < 0)
            std::swap(b, c);
        for (const std::uint32_t corner : {a, b, c})
            result.corners.push_back(keep(corner));
    };
    for (std::size_t n = 0; n < volume.size(); ++n) {
        const auto values = volume.padded(n);
        const Volume::Place &place = volume.placeOf(n);
        for (int x = 0; x < Side; ++x) {
            for (int y = 0; y < Side; ++y) {
                for (int z = 0; z < Side; ++z) {
                    const bool here = values[paddedAt(x, y, z)] > Iso;
                    const int i = place[0] * Side + x;
                    const int j = place[1] * Side + y;
                    const int k = place[2] * Side + z;
                    for (int axis = 0; axis < 3; ++axis) {
                        int next[3] = {x, y, z};
                        ++next[axis];
                        if ((values[paddedAt(next[0], next[1], next[2])] > Iso) == here)
                            continue;
                        // The four cubes around the edge share it.
                        const int u = (axis + 1) % 3;
                        const int w = (axis + 2) % 3;
                        std::uint32_t around[4];
                        bool found = true;
                        const int steps[4][2] = {{0, 0}, {-1, 0}, {-1, -1}, {0, -1}};
                        for (int s = 0; s < 4; ++s) {
                            int cube[3] = {i, j, k};
                            cube[u] += steps[s][0];
                            cube[w] += steps[s][1];
                            const auto vertex = vertexOf.find(Volume::keyOf(cube[0], cube[1], cube[2]));
                            if (vertex == vertexOf.end()) {
                                found = false;
                                break;
                            }
                            around[s] = vertex->second;
                        }
                        if (!found)
                            continue;
                        addTriangle(around[0], around[1], around[2]);
                        addTriangle(around[0], around[2], around[3]);
                    }
                }
            }
        }
    }
    return result;
}

} // namespace neweden

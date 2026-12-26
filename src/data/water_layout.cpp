// SPDX-License-Identifier: GPL-3.0-only
#include "water_layout.h"

#include "fall_lip.h"
#include "river_path.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <map>
#include <numeric>
#include <optional>
#include <utility>

namespace neweden {

namespace {

constexpr float WidestRiver = 40; // metres from its middle to a bank; water beyond that is lake
constexpr float LeastFall = 3; // metres down
constexpr float RiverSpeed = 0.9f; // metres a second, at which the simulated rivers run
constexpr std::size_t LeastLake = 9; // points of the ground, if there's a river beside it

using Corner = std::array<int, 2>; // column and row

// One value for each of the ground's points.
class Marks
{
public:
    explicit Marks(const PlayfieldGround &ground)
        : m_width(int(ground.gridWidth)), m_height(int(ground.gridHeight)),
          m_marks(std::size_t(m_width) * std::size_t(m_height))
    {
    }

    bool contains(int column, int row) const
    {
        return column >= 0 && row >= 0 && column < m_width && row < m_height;
    }
    bool at(int column, int row) const { return contains(column, row) && m_marks[index(column, row)]; }
    void set(int column, int row)
    {
        if (contains(column, row))
            m_marks[index(column, row)] = 1;
    }
    int width() const { return m_width; }
    int height() const { return m_height; }

    // Also marks the points next to marked ones, corners included, that may be marked.
    void grow(const std::function<bool(int, int)> &mayBe)
    {
        const Marks before = *this;
        for (int row = 0; row < m_height; ++row) {
            for (int column = 0; column < m_width; ++column) {
                if (before.at(column, row) || !before.hasNeighbour(column, row))
                    continue;
                if (mayBe(column, row))
                    set(column, row);
            }
        }
    }

private:
    std::size_t index(int column, int row) const
    {
        return std::size_t(row) * std::size_t(m_width) + std::size_t(column);
    }
    bool hasNeighbour(int column, int row) const
    {
        for (int down = -1; down <= 1; ++down) {
            for (int across = -1; across <= 1; ++across) {
                if (at(column + across, row + down))
                    return true;
            }
        }
        return false;
    }

    int m_width;
    int m_height;
    std::vector<char> m_marks;
};

float middleOf(std::vector<float> values)
{
    if (values.empty())
        return 0;
    const auto middle = values.begin() + std::ptrdiff_t(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}

// ---- Rivers ----

float lengthOf(const RiverPath &reach)
{
    float length = 0;
    for (std::size_t i = 1; i < reach.points.size(); ++i)
        length += std::hypot(reach.points[i].x - reach.points[i - 1].x,
                             reach.points[i].z - reach.points[i - 1].z);
    return length;
}

// The way that water takes across a lake to a place where it leaves is no river. It's shorter than it
// is wide, and so are all that it meets.
std::vector<char> findRivers(const RiverNetwork &network)
{
    std::vector<char> isRiver(network.reaches.size());
    for (std::size_t i = 0; i < isRiver.size(); ++i) {
        const RiverPath &reach = network.reaches[i];
        std::vector<float> widths;
        for (const RiverPath::Point &point : reach.points)
            widths.push_back(std::min(point.left, WidestRiver) + std::min(point.right, WidestRiver));
        isRiver[i] = reach.points.size() >= 2 && lengthOf(reach) > middleOf(std::move(widths));
    }
    for (bool isNew = true; isNew;) {
        isNew = false;
        for (std::size_t i = 0; i < isRiver.size(); ++i) {
            const RiverPath &reach = network.reaches[i];
            if (isRiver[i] || reach.points.size() < 2)
                continue;
            for (std::size_t j = 0; j < isRiver.size() && !isRiver[i]; ++j) {
                const RiverPath &other = network.reaches[j];
                isRiver[i] = isRiver[j]
                             && (other.from == reach.from || other.from == reach.to
                                 || other.to == reach.from || other.to == reach.to);
            }
            isNew = isNew || isRiver[i];
        }
    }
    return isRiver;
}

// Whether all of a reach runs between the banks of others that are there.
bool isInOthers(const RiverNetwork &network, const std::vector<char> &isThere, std::size_t reach,
                float cellSize)
{
    return std::ranges::all_of(network.reaches[reach].points, [&](const RiverPath::Point &point) {
        for (std::size_t i = 0; i < network.reaches.size(); ++i) {
            if (!isThere[i] || i == reach || network.reaches[i].body != network.reaches[reach].body)
                continue;
            for (const RiverPath::Point &other : network.reaches[i].points) {
                const float x = point.x - other.x, z = point.z - other.z;
                const float along = x * other.way[0] + z * other.way[1];
                const float left = z * other.way[0] - x * other.way[1];
                if (std::abs(along) <= cellSize && left <= std::min(other.left, WidestRiver)
                    && -left <= std::min(other.right, WidestRiver))
                    return true;
            }
        }
        return false;
    });
}

// Whether water can get from one node to another without a certain reach.
bool isLinked(const RiverNetwork &network, const std::vector<char> &isThere, std::size_t from,
              std::size_t to, std::size_t without)
{
    std::vector<char> reached(network.nodes.size());
    reached[from] = 1;
    for (std::vector<std::size_t> next{from}; !next.empty();) {
        const std::size_t node = next.back();
        next.pop_back();
        for (std::size_t i = 0; i < network.reaches.size(); ++i) {
            const RiverPath &reach = network.reaches[i];
            if (!isThere[i] || i == without || reach.from != node || reached[reach.to])
                continue;
            reached[reach.to] = 1;
            next.push_back(reach.to);
        }
    }
    return reached[to];
}

// The rivers among a network's reaches, as few as tell the same. Where the ground's points let two
// branches run side by side in one channel, one is enough, and what's left without a fork between
// is one river.
RiverNetwork simplified(const RiverNetwork &network, float cellSize)
{
    std::vector<char> isThere = findRivers(network);
    std::vector<std::size_t> shortestFirst(network.reaches.size());
    std::iota(shortestFirst.begin(), shortestFirst.end(), std::size_t(0));
    std::ranges::stable_sort(shortestFirst, {},
                             [&](std::size_t i) { return lengthOf(network.reaches[i]); });
    for (const std::size_t i : shortestFirst) {
        const RiverPath &reach = network.reaches[i];
        if (isThere[i] && isLinked(network, isThere, reach.from, reach.to, i)
            && isInOthers(network, isThere, i, cellSize))
            isThere[i] = 0;
    }
    RiverNetwork result;
    result.nodes = network.nodes;
    for (std::size_t i = 0; i < isThere.size(); ++i) {
        if (isThere[i])
            result.reaches.push_back(network.reaches[i]);
    }
    std::vector<RiverPath> &reaches = result.reaches;
    for (std::size_t node = 0; node < result.nodes.size(); ++node) {
        const auto endsHere = [node](const RiverPath &one) { return one.to == node; };
        const auto startsHere = [node](const RiverPath &one) { return one.from == node; };
        const auto in = std::ranges::find_if(reaches, endsHere);
        const auto out = std::ranges::find_if(reaches, startsHere);
        if (in == reaches.end() || out == reaches.end() || in == out || in->body != out->body
            || std::ranges::count_if(reaches, endsHere) != 1
            || std::ranges::count_if(reaches, startsHere) != 1)
            continue;
        in->points.insert(in->points.end(), out->points.begin() + 1, out->points.end());
        in->to = out->to;
        in->end = out->end;
        in->spill = out->spill;
        in->drop = out->drop;
        in->into = out->into;
        in->edge = out->edge;
        reaches.erase(out);
    }
    return result;
}

// Square metres of water across a reach, in most places.
float sectionOf(const RiverPath &reach, const PlayfieldGround &ground)
{
    constexpr int Samples = 9;
    std::vector<float> sections;
    for (const RiverPath::Point &point : reach.points) {
        const float left = std::min(point.left, WidestRiver);
        const float width = left + std::min(point.right, WidestRiver);
        float depth = 0;
        for (int i = 0; i < Samples; ++i) {
            const float across = left - width * (float(i) + 0.5f) / Samples;
            depth += std::max(point.level
                                      - groundHeightAt(ground, point.x - point.way[1] * across,
                                                       point.z + point.way[0] * across),
                              0.0f);
        }
        sections.push_back(depth / Samples * width);
    }
    return middleOf(std::move(sections));
}

// Cubic metres a second in each reach. What comes to a fork is shared out among its branches, and
// where branches meet it adds up again.
std::vector<float> flowsOf(const RiverNetwork &network, const PlayfieldGround &ground)
{
    std::vector<float> sections;
    for (const RiverPath &reach : network.reaches)
        sections.push_back(sectionOf(reach, ground));
    std::vector<std::optional<float>> flows(sections.size());
    const std::function<float(std::size_t)> flowOf = [&](std::size_t i) {
        if (flows[i])
            return *flows[i];
        flows[i] = sections[i] * RiverSpeed; // also stands in if it runs in a circle
        const std::size_t start = network.reaches[i].from;
        float comes = 0, branches = 0;
        bool isSource = true;
        for (std::size_t j = 0; j < sections.size(); ++j) {
            if (network.reaches[j].to == start) {
                comes += flowOf(j);
                isSource = false;
            }
            if (network.reaches[j].from == start)
                branches += sections[j];
        }
        if (!isSource && branches > 0)
            flows[i] = comes * sections[i] / branches;
        return *flows[i];
    };
    std::vector<float> result;
    for (std::size_t i = 0; i < sections.size(); ++i)
        result.push_back(flowOf(i));
    return result;
}

std::vector<float> smoothed(const std::vector<float> &values)
{
    constexpr std::size_t Beside = 2;
    std::vector<float> result;
    for (std::size_t i = 0; i < values.size(); ++i) {
        const std::size_t first = i > Beside ? i - Beside : 0;
        const std::size_t last = std::min(i + Beside, values.size() - 1);
        float sum = 0;
        for (std::size_t j = first; j <= last; ++j)
            sum += values[j];
        result.push_back(sum / float(last - first + 1));
    }
    return result;
}

using RiverPoints = std::vector<LaidRiver::Point>;

// Marks the points between two that are needed to tell the river's course, level and width.
void keepNeeded(const RiverPoints &points, std::size_t first, std::size_t last,
                std::vector<char> &isKept)
{
    constexpr float Aside = 1.5f, Level = 0.25f, Width = 4; // metres that may be lost
    if (last <= first + 1)
        return;
    const std::array<float, 3> &a = points[first].place, &b = points[last].place;
    const float x = b[0] - a[0], z = b[2] - a[2];
    const float square = std::max(x * x + z * z, 1e-6f);
    float worst = 1;
    std::size_t needed = first;
    for (std::size_t i = first + 1; i < last; ++i) {
        const std::array<float, 3> &p = points[i].place;
        const float share =
                std::clamp(((p[0] - a[0]) * x + (p[2] - a[2]) * z) / square, 0.0f, 1.0f);
        const float aside = std::hypot(p[0] - a[0] - x * share, p[2] - a[2] - z * share);
        const float level = std::abs(p[1] - std::lerp(a[1], b[1], share));
        const float width =
                std::abs(points[i].width - std::lerp(points[first].width, points[last].width, share));
        const float error = std::max({aside / Aside, level / Level, width / Width});
        if (error > worst) {
            worst = error;
            needed = i;
        }
    }
    if (needed == first)
        return;
    isKept[needed] = 1;
    keepNeeded(points, first, needed, isKept);
    keepNeeded(points, needed, last, isKept);
}

// Lets the curve run smoothly through its points, and never up between two of them.
void addHandles(RiverPoints &points)
{
    const auto between = [&points](std::size_t i) { // points i and i + 1
        const std::array<float, 3> &a = points[i].place, &b = points[i + 1].place;
        return std::hypot(b[0] - a[0], b[2] - a[2]);
    };
    for (std::size_t i = 0; i < points.size(); ++i) {
        const std::size_t before = i > 0 ? i - 1 : i, after = i + 1 < points.size() ? i + 1 : i;
        const std::array<float, 3> &a = points[before].place, &b = points[after].place;
        const float x = b[0] - a[0], z = b[2] - a[2], length = std::hypot(x, z);
        if (length <= 0)
            continue;
        // The slope that keeps a curve from overshooting: none if it's level on either side.
        float slope = 0;
        if (before < i && after > i && between(before) > 0 && between(i) > 0) {
            const float in = (points[i].place[1] - a[1]) / between(before);
            const float out = (b[1] - points[i].place[1]) / between(i);
            if (in < 0 && out < 0)
                slope = 2 * in * out / (in + out);
        } else {
            slope = (b[1] - a[1]) / length;
        }
        const auto handle = [&](float distance) {
            return std::array{x / length * distance, slope * distance, z / length * distance};
        };
        if (before < i)
            points[i].before = handle(-between(before) / 3);
        if (after > i)
            points[i].after = handle(between(i) / 3);
    }
}

// Where the river goes on past its last point: over a fall's lip, or into the water below.
std::optional<std::array<float, 3>> endOf(const RiverPath &reach, std::span<const WaterBody> bodies,
                                          std::span<const LaidFall> falls,
                                          const PlayfieldGround &ground)
{
    if (reach.end == RiverPath::End::Junction || reach.end == RiverPath::End::Edge)
        return std::nullopt;
    const RiverPath::Point &last = reach.points.back();
    std::optional<std::array<float, 3>> place;
    float nearest = WidestRiver;
    for (const LaidFall &fall : falls) {
        const float distance = std::hypot(fall.lip[0] - last.x, fall.lip[2] - last.z);
        if (distance < nearest && std::abs(fall.lip[1] - last.level) < LeastFall) {
            nearest = distance;
            place = fall.lip;
        }
    }
    if (place || !reach.into)
        return place;
    const WaterBody &body = bodies[*reach.into];
    nearest = 2 * WidestRiver;
    for (std::size_t i = 0; i < body.points.size(); ++i) {
        const float x = float(body.points[i] % ground.gridWidth) * ground.cellSize;
        const float z = float(body.points[i] / ground.gridWidth) * ground.cellSize;
        const float distance = std::hypot(x - last.x, z - last.z);
        if (distance < nearest) {
            nearest = distance;
            place = {x, body.levels[i], z};
        }
    }
    return place;
}

LaidRiver layRiver(const RiverPath &reach, float flow, std::span<const WaterBody> bodies,
                   std::span<const LaidFall> falls, const PlayfieldGround &ground,
                   const SeaMap &sea)
{
    LaidRiver river;
    river.kind = bodies[reach.body].type;
    river.flow = flow;
    std::vector<float> widths, asides;
    for (const RiverPath::Point &point : reach.points) {
        const float left = std::min(point.left, WidestRiver);
        const float right = std::min(point.right, WidestRiver);
        widths.push_back(left + right);
        asides.push_back((left - right) / 2);
    }
    widths = smoothed(widths);
    asides = smoothed(asides);
    RiverPoints points;
    const std::size_t count = reach.points.size();
    for (std::size_t i = 0; i < count; ++i) {
        const RiverPath::Point &point = reach.points[i];
        // Its ends stay where other reaches meet it.
        constexpr float Ends = 4; // points
        const float share = std::min(float(std::min(i, count - 1 - i)) / Ends, 1.0f);
        const float aside = asides[i] * share;
        LaidRiver::Point laid;
        laid.place = {point.x - point.way[1] * aside, point.level, point.z + point.way[0] * aside};
        laid.width = widths[i];
        if (i > 0)
            laid.place[1] = std::min(laid.place[1], points.back().place[1]);
        points.push_back(laid);
    }
    if (auto end = endOf(reach, bodies, falls, ground)) {
        (*end)[1] = std::min((*end)[1], points.back().place[1]);
        LaidRiver::Point laid = points.back();
        const bool isThere = std::hypot((*end)[0] - laid.place[0], (*end)[2] - laid.place[2])
                             < ground.cellSize;
        laid.place = *end;
        if (isThere && points.size() > 2)
            points.back() = laid;
        else
            points.push_back(laid);
    }
    const std::array<float, 3> &last = points.back().place;
    const float near = 2 * ground.cellSize;
    const float width = float(ground.cellsAcross) * ground.cellSize;
    const float height = float(ground.cellsDown) * ground.cellSize;
    river.runsOut = reach.end == RiverPath::End::Edge || sea.isNear(last[0], last[2], near)
                    || last[0] <= near || last[2] <= near || last[0] >= width - near
                    || last[2] >= height - near;

    std::vector<char> isKept(points.size());
    isKept.front() = isKept.back() = 1;
    keepNeeded(points, 0, points.size() - 1, isKept);
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (isKept[i])
            river.points.push_back(points[i]);
    }
    addHandles(river.points);
    return river;
}

// Marks the ground's points under a reach.
void markRiver(const RiverPath &reach, const PlayfieldGround &ground, Marks &marks)
{
    const float step = ground.cellSize / 2;
    for (std::size_t i = 0; i + 1 < reach.points.size(); ++i) {
        const RiverPath::Point &a = reach.points[i], &b = reach.points[i + 1];
        const int steps = int(std::ceil(std::hypot(b.x - a.x, b.z - a.z) / step)) + 1;
        for (int n = 0; n <= steps; ++n) {
            const float share = float(n) / float(steps);
            const float x = std::lerp(a.x, b.x, share), z = std::lerp(a.z, b.z, share);
            const float left = std::min(std::lerp(a.left, b.left, share), WidestRiver);
            const float right = std::min(std::lerp(a.right, b.right, share), WidestRiver);
            for (float across = -right; across < left + step; across += step) {
                const float to = std::min(across, left);
                marks.set(int(std::lround((x - a.way[1] * to) / ground.cellSize)),
                          int(std::lround((z + a.way[0] * to) / ground.cellSize)));
            }
        }
    }
}

// ---- Lakes ----

// Where marked points only meet at a corner, an outline would touch itself. Marks one of the two
// others there as well: the one with the higher ground, which has no water.
void closeCorners(Marks &marks, const PlayfieldGround &ground)
{
    const auto height = [&ground](int column, int row) {
        return ground.heights[std::size_t(row) * ground.gridWidth + std::size_t(column)];
    };
    for (bool isNew = true; isNew;) {
        isNew = false;
        for (int row = 0; row + 1 < marks.height(); ++row) {
            for (int column = 0; column + 1 < marks.width(); ++column) {
                const bool first = marks.at(column, row), second = marks.at(column + 1, row);
                if (first == second || marks.at(column + 1, row + 1) != first
                    || marks.at(column, row + 1) != second)
                    continue;
                const Corner one = first ? Corner{column + 1, row} : Corner{column, row};
                const Corner other = first ? Corner{column, row + 1} : Corner{column + 1, row + 1};
                const bool isOne = height(one[0], one[1]) >= height(other[0], other[1]);
                marks.set((isOne ? one : other)[0], (isOne ? one : other)[1]);
                isNew = true;
            }
        }
    }
}

// The corners of the squares around the marked points, in order round the largest piece. A square's
// first corner has the numbers of its point.
std::vector<Corner> traceOutline(const Marks &marks)
{
    constexpr std::array<Corner, 4> Ways{{{1, 0}, {0, 1}, {-1, 0}, {0, -1}}};
    constexpr std::array<Corner, 4> Starts{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};
    constexpr std::array<Corner, 4> Beyond{{{0, -1}, {1, 0}, {0, 1}, {-1, 0}}};
    // Sides between a marked and an unmarked point, by where they start: bit w for each of the ways.
    std::map<Corner, unsigned> sides;
    for (int row = 0; row < marks.height(); ++row) {
        for (int column = 0; column < marks.width(); ++column) {
            if (!marks.at(column, row))
                continue;
            for (std::size_t way = 0; way < Ways.size(); ++way) {
                if (!marks.at(column + Beyond[way][0], row + Beyond[way][1]))
                    sides[{column + Starts[way][0], row + Starts[way][1]}] |= 1u << way;
            }
        }
    }
    std::vector<Corner> largest;
    long long most = 0;
    while (!sides.empty()) {
        std::vector<Corner> loop;
        long long area = 0;
        Corner at = sides.begin()->first;
        std::size_t way = 0;
        for (auto here = sides.begin(); here != sides.end(); here = sides.find(at)) {
            // Where two pieces touch at a corner, it stays with its own.
            std::size_t next = (way + 1) % Ways.size();
            for (std::size_t tried = 0; !(here->second >> next & 1u) && tried < Ways.size(); ++tried)
                next = (next + Ways.size() - 1) % Ways.size();
            way = next;
            here->second &= ~(1u << way);
            if (here->second == 0)
                sides.erase(here);
            loop.push_back(at);
            const Corner to{at[0] + Ways[way][0], at[1] + Ways[way][1]};
            area += (long long)at[0] * to[1] - (long long)to[0] * at[1];
            at = to;
            if (at == loop.front())
                break;
        }
        if (area > most) { // that of an island is negative
            most = area;
            largest = std::move(loop);
        }
    }
    return largest;
}

struct OutlinePoint
{
    std::array<float, 2> place{};
    float mayMove = 0; // metres that the outline may pass it by
};

float distanceTo(std::array<float, 2> p, std::array<float, 2> a, std::array<float, 2> b)
{
    const float x = b[0] - a[0], z = b[1] - a[1], square = x * x + z * z;
    const float share =
            square > 0 ? std::clamp(((p[0] - a[0]) * x + (p[1] - a[1]) * z) / square, 0.0f, 1.0f)
                       : 0;
    return std::hypot(p[0] - a[0] - x * share, p[1] - a[1] - z * share);
}

// Adds the needed points from first up to, but without, last. The points go round.
void addNeeded(const std::vector<OutlinePoint> &points, std::size_t first, std::size_t last,
               float strictness, std::vector<std::array<float, 2>> &needed)
{
    const auto at = [&points](std::size_t i) -> const OutlinePoint & {
        return points[i % points.size()];
    };
    float worst = 1;
    std::size_t split = first;
    for (std::size_t i = first + 1; i < last; ++i) {
        const float error = distanceTo(at(i).place, at(first).place, at(last).place) * strictness
                            / at(i).mayMove;
        if (error > worst) {
            worst = error;
            split = i;
        }
    }
    if (split == first) {
        needed.push_back(at(first).place);
        return;
    }
    addNeeded(points, first, split, strictness, needed);
    addNeeded(points, split, last, strictness, needed);
}

bool crossesItself(const std::vector<std::array<float, 2>> &outline)
{
    const auto side = [](std::array<float, 2> a, std::array<float, 2> b, std::array<float, 2> p) {
        return (b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0]);
    };
    const std::size_t count = outline.size();
    for (std::size_t i = 0; i < count; ++i) {
        const auto &a = outline[i], &b = outline[(i + 1) % count];
        for (std::size_t j = i + 2; j < count; ++j) {
            if (i == 0 && j == count - 1)
                continue; // these two share a corner
            const auto &c = outline[j], &d = outline[(j + 1) % count];
            // Two that are apart can still lie on one line.
            const auto isApart = [&](std::size_t axis) {
                return std::max(a[axis], b[axis]) < std::min(c[axis], d[axis])
                       || std::max(c[axis], d[axis]) < std::min(a[axis], b[axis]);
            };
            if (!isApart(0) && !isApart(1) && side(a, b, c) * side(a, b, d) <= 0
                && side(c, d, a) * side(c, d, b) <= 0)
                return true;
        }
    }
    return false;
}

std::vector<std::array<float, 2>> outlineOf(const Marks &marks, float level,
                                            const PlayfieldGround &ground)
{
    const std::vector<Corner> corners = traceOutline(marks);
    if (corners.empty())
        return {};
    std::vector<OutlinePoint> points;
    std::size_t farthest = 0;
    for (const Corner &corner : corners) {
        OutlinePoint point;
        point.place = {(float(corner[0]) - 0.5f) * ground.cellSize,
                       (float(corner[1]) - 0.5f) * ground.cellSize};
        // Where low ground goes on, the water ends at the outline and not at a shore.
        bool isOpen = false;
        for (int row = corner[1] - 1; row <= corner[1]; ++row) {
            for (int column = corner[0] - 1; column <= corner[0]; ++column) {
                if (marks.contains(column, row) && !marks.at(column, row))
                    isOpen = isOpen
                             || ground.heights[std::size_t(row) * ground.gridWidth
                                               + std::size_t(column)]
                                        < level;
            }
        }
        point.mayMove = ground.cellSize * (isOpen ? 0.5f : 1.0f);
        points.push_back(point);
        const auto distance = [&points](std::size_t i) {
            return std::hypot(points[i].place[0] - points[0].place[0],
                              points[i].place[1] - points[0].place[1]);
        };
        if (distance(points.size() - 1) > distance(farthest))
            farthest = points.size() - 1;
    }
    std::vector<std::array<float, 2>> outline;
    for (float strictness = 1; strictness <= 64; strictness *= 2) {
        outline.clear();
        addNeeded(points, 0, farthest, strictness, outline);
        addNeeded(points, farthest, points.size(), strictness, outline);
        if (outline.size() >= 3 && !crossesItself(outline))
            break;
    }
    return outline;
}

struct LakeWater
{
    LaidLake lake;
    std::vector<std::array<float, 2>> places; // of the ground's points in its water, x and z
};

// The parts of a body that are no river and no sea.
void layLakes(const WaterBody &body, bool standsStill, const PlayfieldGround &ground,
              const SeaMap &sea, const Marks &rivers, const Marks &nearRivers,
              std::vector<LakeWater> &lakes)
{
    const int width = int(ground.gridWidth);
    std::map<std::uint32_t, float> levels; // of the points that no lake has yet
    for (std::size_t i = 0; i < body.points.size(); ++i) {
        const int column = int(body.points[i]) % width, row = int(body.points[i]) / width;
        const std::size_t atSea = std::size_t(row) * sea.width + std::size_t(column);
        const bool isSea = std::uint32_t(column) < sea.width && std::uint32_t(row) < sea.height
                           && sea.points[atSea].distance >= 0;
        if (!isSea && !rivers.at(column, row))
            levels[body.points[i]] = body.levels[i];
    }
    while (!levels.empty()) {
        std::vector<std::uint32_t> piece{levels.begin()->first};
        std::vector<float> pieceLevels{levels.begin()->second};
        levels.erase(levels.begin());
        std::size_t away = 0; // from any river
        for (std::size_t i = 0; i < piece.size(); ++i) {
            const int column = int(piece[i]) % width, row = int(piece[i]) / width;
            away += nearRivers.at(column, row) ? 0 : 1;
            for (const Corner &way : {Corner{1, 0}, Corner{-1, 0}, Corner{0, 1}, Corner{0, -1}}) {
                if (!rivers.contains(column + way[0], row + way[1]))
                    continue;
                const auto next = levels.find(std::uint32_t((row + way[1]) * width + column + way[0]));
                if (next == levels.end())
                    continue;
                piece.push_back(next->first);
                pieceLevels.push_back(next->second);
                levels.erase(next);
            }
        }
        // Between a river's bank and what the path has of it, some points are always left over.
        const bool isAlone = piece.size() == body.points.size();
        if (!isAlone && away < LeastLake)
            continue;
        LakeWater laid;
        LaidLake &lake = laid.lake;
        lake.kind = body.type;
        lake.level = middleOf(std::move(pieceLevels));
        lake.standsStill = standsStill;
        Marks marks(ground);
        for (const std::uint32_t point : piece) {
            const int column = int(point) % width, row = int(point) / width;
            marks.set(column, row);
            laid.places.push_back({float(column) * ground.cellSize, float(row) * ground.cellSize});
        }
        // A river that comes in or goes out begins inside the lake.
        marks.grow([&rivers](int column, int row) { return rivers.at(column, row); });
        for (int ring = 0; ring < 2; ++ring) {
            marks.grow([&](int column, int row) {
                return ground.heights[std::size_t(row) * ground.gridWidth + std::size_t(column)]
                       >= lake.level;
            });
        }
        closeCorners(marks, ground);
        lake.outline = outlineOf(marks, lake.level, ground);
        if (lake.outline.size() >= 3)
            lakes.push_back(std::move(laid));
    }
}

// Two outlines can lie apart although their waters are one: the path of a river ends a little before
// the lake it runs into.
void runIntoLake(LaidRiver &river, std::span<const LakeWater> lakes, float cellSize)
{
    constexpr float SameLevel = 1; // metres
    LaidRiver::Point end = river.points.back();
    const std::array<float, 3> last = end.place;
    float nearest = WidestRiver;
    for (const LakeWater &one : lakes) {
        if (std::abs(one.lake.level - last[1]) > SameLevel)
            continue;
        for (const auto &[x, z] : one.places) {
            const float distance = std::hypot(x - last[0], z - last[2]);
            if (distance < nearest) {
                nearest = distance;
                end.place = {x, std::min(one.lake.level, last[1]), z};
            }
        }
    }
    if (nearest <= cellSize / 2 || nearest >= WidestRiver)
        return;
    river.points.push_back(end);
    addHandles(river.points);
}

// The body whose water runs over a fall's lip.
const WaterBody *sourceOf(const FallGuide &fall, std::span<const WaterBody> bodies,
                          const PlayfieldGround &ground)
{
    const float along = fall.profile.front()[0], level = fall.profile.front()[1];
    const float across = (fall.widths.front().left + fall.widths.front().right) / 2;
    const float x = fall.way[0] * along - fall.way[1] * across;
    const float z = fall.way[1] * along + fall.way[0] * across;
    const WaterBody *source = nullptr;
    float nearest = 3 * ground.cellSize;
    for (const WaterBody &body : bodies) {
        for (std::size_t i = 0; i < body.points.size(); ++i) {
            const float distance =
                    std::hypot(float(body.points[i] % ground.gridWidth) * ground.cellSize - x,
                               float(body.points[i] / ground.gridWidth) * ground.cellSize - z);
            if (distance < nearest && std::abs(body.levels[i] - level) < 1) {
                nearest = distance;
                source = &body;
            }
        }
    }
    return source;
}

LaidFall layFall(const FallOfKind &fall, std::span<const WaterBody> bodies,
                 const PlayfieldGround &ground)
{
    FallGuide wide = widenedLip(fall.guide, ground);
    const WaterBody *source = sourceOf(fall.guide, bodies, ground);
    const float along = wide.profile.front()[0], level = wide.profile.front()[1];
    FallGuide::Width &lip = wide.widths.front();
    if (source) {
        // Low ground can go on past the water that comes to the lip.
        const FallGuide::Width drawn = fall.guide.widths.front();
        float left = drawn.right, right = drawn.left;
        for (const std::uint32_t point : source->points) {
            const float x = float(point % ground.gridWidth) * ground.cellSize;
            const float z = float(point / ground.gridWidth) * ground.cellSize;
            const float before = along - (x * wide.way[0] + z * wide.way[1]);
            const float across = z * wide.way[0] - x * wide.way[1];
            if (std::abs(before) > 2 * ground.cellSize || across < lip.left || across > lip.right)
                continue;
            left = std::min(left, across - ground.cellSize);
            right = std::max(right, across + ground.cellSize);
        }
        if (left < right) {
            lip.left = std::max(lip.left, left);
            lip.right = std::min(lip.right, right);
        } else {
            lip = drawn;
        }
    }
    const float across = (lip.left + lip.right) / 2;
    LaidFall laid;
    laid.kind = source ? source->type : fall.kind;
    laid.way = wide.way;
    laid.lip = {wide.way[0] * along - wide.way[1] * across, level,
                wide.way[1] * along + wide.way[0] * across};
    laid.width = lip.right - lip.left;
    laid.drop = level - wide.poolLevel.value_or(wide.profile.back()[1]);
    laid.reach = std::max(wide.profile.back()[0] - along, 0.0f);
    laid.flow = float(dischargeOf(standingFlow(wide, ground)));
    return laid;
}

} // namespace

WaterLayout layOutWater(std::span<const WaterBody> bodies, std::span<const FallOfKind> falls,
                        const PlayfieldGround &ground, const SeaMap &sea)
{
    WaterLayout layout;
    for (const FallOfKind &fall : falls) {
        if (fall.guide.profile.empty() || fall.guide.widths.empty())
            continue;
        const LaidFall laid = layFall(fall, bodies, ground);
        if (laid.drop >= LeastFall && laid.width > 0)
            layout.falls.push_back(laid);
    }

    const RiverNetwork network = simplified(findRiverNetwork(bodies, ground), ground.cellSize);
    const std::vector<float> flows = flowsOf(network, ground);
    std::vector<char> runs(bodies.size()); // whether water runs in or out
    std::vector<Marks> rivers(bodies.size(), Marks(ground));
    for (std::size_t i = 0; i < network.reaches.size(); ++i) {
        const RiverPath &reach = network.reaches[i];
        runs[reach.body] = 1;
        layout.rivers.push_back(layRiver(reach, flows[i], bodies, layout.falls, ground, sea));
        markRiver(reach, ground, rivers[reach.body]);
        // All the water of a river that ends at a fall goes over that.
        for (LaidFall &fall : layout.falls) {
            const std::array<float, 3> &end = layout.rivers.back().points.back().place;
            if (std::hypot(end[0] - fall.lip[0], end[2] - fall.lip[2]) < 0.01f)
                fall.flow = flows[i];
        }
    }
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        // Low ground beside it that leads to no other water is no outlet.
        for (const std::optional<std::size_t> into : bodies[i].spillsInto) {
            if (into)
                runs[i] = runs[*into] = 1;
        }
    }
    std::vector<LakeWater> lakes;
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        Marks nearRivers = rivers[i];
        for (int ring = 0; ring < 2; ++ring)
            nearRivers.grow([](int, int) { return true; });
        layLakes(bodies[i], !runs[i], ground, sea, rivers[i], nearRivers, lakes);
    }
    for (std::size_t i = 0; i < layout.rivers.size(); ++i) {
        const RiverPath &reach = network.reaches[i];
        LaidRiver &river = layout.rivers[i];
        const std::array<float, 3> &end = river.points.back().place;
        const bool isAtFall = std::ranges::any_of(
                layout.falls, [&end](const LaidFall &fall) { return fall.lip == end; });
        const bool isInRiver = reach.into
                               && rivers[*reach.into].at(int(std::lround(end[0] / ground.cellSize)),
                                                         int(std::lround(end[2] / ground.cellSize)));
        if (reach.end != RiverPath::End::Junction && !river.runsOut && !isAtFall && !isInRiver)
            runIntoLake(river, lakes, ground.cellSize);
    }
    for (LakeWater &one : lakes)
        layout.lakes.push_back(std::move(one.lake));

    std::ranges::stable_sort(layout.lakes, std::greater{}, &LaidLake::level);
    std::ranges::stable_sort(layout.rivers, std::greater{},
                             [](const LaidRiver &one) { return one.points.front().place[1]; });
    std::ranges::stable_sort(layout.falls, std::greater{},
                             [](const LaidFall &one) { return one.lip[1]; });
    return layout;
}

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#include "placed_water.h"

#include "fall_lip.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numeric>
#include <optional>
#include <utility>

namespace neweden {

namespace {

// Two waters are joined if one ends this near to the other, as the editor has it.
constexpr float Near = 2; // metres across the map
constexpr float NearLevel = 1; // metres up or down
constexpr float Slowest = 0.05f, Fastest = 4; // metres a second that a stated flow can come to

using Place = std::array<float, 2>; // x and z

// Some places in the river's middle, from upstream down.
struct Course
{
    std::vector<RiverPath::Point> points;
};

struct Fall
{
    const LaidFall *laid = nullptr;
    Place lip{};
    // How far out from the lip a place is, and how far to the left of its middle.
    float along(Place place) const
    {
        return (place[0] - lip[0]) * laid->way[0] + (place[1] - lip[1]) * laid->way[1];
    }
    float across(Place place) const
    {
        return (place[1] - lip[1]) * laid->way[0] - (place[0] - lip[0]) * laid->way[1];
    }
};

// Where a place is, as seen from a river.
struct Beside
{
    float beyond = std::numeric_limits<float>::infinity(); // metres past its bank; below 0 inside
    float middle = std::numeric_limits<float>::infinity(); // metres from its middle
    float level = 0; // of its water there
    float past = 0; // metres past its last place; below 0 for metres before its first one
};

Place placeOf(const PlayfieldGround &ground, std::size_t point)
{
    return {float(point % ground.gridWidth) * ground.cellSize,
            float(point / ground.gridWidth) * ground.cellSize};
}

// Places on the river's curve that are no more than spacing apart.
Course courseOf(const LaidRiver &river, float spacing)
{
    struct At
    {
        std::array<float, 3> place{};
        float width = 0;
        float along = 0; // metres from the start
    };
    constexpr int Pieces = 64; // that each stretch of the curve is measured in
    std::vector<At> fine;
    for (std::size_t i = 0; i + 1 < river.points.size(); ++i) {
        const LaidRiver::Point &a = river.points[i], &b = river.points[i + 1];
        for (int n = i == 0 ? 0 : 1; n <= Pieces; ++n) {
            const float t = float(n) / Pieces, s = 1 - t;
            At at;
            for (std::size_t axis = 0; axis < 3; ++axis)
                at.place[axis] = s * s * s * a.place[axis]
                        + 3 * s * s * t * (a.place[axis] + a.after[axis])
                        + 3 * s * t * t * (b.place[axis] + b.before[axis]) + t * t * t * b.place[axis];
            at.width = std::lerp(a.width, b.width, t);
            if (!fine.empty())
                at.along = fine.back().along
                        + std::hypot(at.place[0] - fine.back().place[0], at.place[2] - fine.back().place[2]);
            fine.push_back(at);
        }
    }
    Course course;
    if (fine.empty() || fine.back().along <= 0)
        return course;
    const int steps = int(std::ceil(fine.back().along / spacing));
    std::size_t next = 1;
    for (int i = 0; i <= steps; ++i) {
        const float along = fine.back().along * float(i) / float(steps);
        while (next + 1 < fine.size() && fine[next].along < along)
            ++next;
        const At &a = fine[next - 1], &b = fine[next];
        const float share =
                b.along > a.along ? std::clamp((along - a.along) / (b.along - a.along), 0.0f, 1.0f) : 0;
        RiverPath::Point point;
        point.x = std::lerp(a.place[0], b.place[0], share);
        point.z = std::lerp(a.place[2], b.place[2], share);
        point.level = std::lerp(a.place[1], b.place[1], share);
        point.left = point.right = std::lerp(a.width, b.width, share) / 2;
        course.points.push_back(point);
    }
    for (std::size_t i = 0; i < course.points.size(); ++i) {
        const RiverPath::Point &a = course.points[i > 0 ? i - 1 : 0];
        const RiverPath::Point &b = course.points[std::min(i + 1, course.points.size() - 1)];
        const float length = std::max(std::hypot(b.x - a.x, b.z - a.z), 1e-6f);
        course.points[i].way = {(b.x - a.x) / length, (b.z - a.z) / length};
    }
    return course;
}

// The place as seen from one stretch of the course, between point i and the next.
Beside besideStretch(const Course &course, std::size_t i, Place place)
{
    const RiverPath::Point &a = course.points[i], &b = course.points[i + 1];
    const float x = b.x - a.x, z = b.z - a.z, square = std::max(x * x + z * z, 1e-6f);
    const float whole = ((place[0] - a.x) * x + (place[1] - a.z) * z) / square;
    const float share = std::clamp(whole, 0.0f, 1.0f);
    Beside beside;
    const float length = std::sqrt(square);
    if (whole < 0 && i == 0)
        beside.past = whole * length;
    else if (whole > 1 && i + 2 == course.points.size())
        beside.past = (whole - 1) * length;
    // Past its ends the river goes on straight, so that it ends in a line across.
    const float at = beside.past != 0 ? whole : share;
    beside.middle = std::hypot(place[0] - a.x - x * at, place[1] - a.z - z * at);
    beside.beyond = beside.middle - std::lerp(a.left, b.left, share);
    beside.level = std::lerp(a.level, b.level, share);
    return beside;
}

Beside besideOf(const Course &course, Place place)
{
    Beside nearest;
    for (std::size_t i = 0; i + 1 < course.points.size(); ++i) {
        const Beside here = besideStretch(course, i, place);
        if (std::max(here.beyond, std::abs(here.past))
            < std::max(nearest.beyond, std::abs(nearest.past)))
            nearest = here;
    }
    return nearest;
}

bool isInside(const std::vector<Place> &outline, Place place)
{
    bool inside = false;
    for (std::size_t i = 0, j = outline.size() - 1; i < outline.size(); j = i++) {
        const Place &a = outline[i], &b = outline[j];
        if ((a[1] > place[1]) != (b[1] > place[1])
            && place[0] < (b[0] - a[0]) * (place[1] - a[1]) / (b[1] - a[1]) + a[0])
            inside = !inside;
    }
    return inside;
}

float distanceTo(const std::vector<Place> &outline, Place place)
{
    if (isInside(outline, place))
        return 0;
    float nearest = std::numeric_limits<float>::infinity();
    for (std::size_t i = 0, j = outline.size() - 1; i < outline.size(); j = i++) {
        const Place &a = outline[j], &b = outline[i];
        const float x = b[0] - a[0], z = b[1] - a[1], square = x * x + z * z;
        const float share = square > 0
                ? std::clamp(((place[0] - a[0]) * x + (place[1] - a[1]) * z) / square, 0.0f, 1.0f)
                : 0;
        nearest = std::min(nearest, std::hypot(place[0] - a[0] - x * share, place[1] - a[1] - z * share));
    }
    return nearest;
}

// The ground's points in a box, for each that is in it.
template<typename Visit>
void visitPoints(const PlayfieldGround &ground, float lowX, float highX, float lowZ, float highZ,
                 const Visit &visit)
{
    const auto limit = [&ground](float place, std::uint32_t count) {
        return long(std::clamp(place / ground.cellSize, -1.0f, float(count)));
    };
    for (long row = std::max(limit(lowZ, ground.gridHeight), 0l);
         row <= std::min(limit(highZ, ground.gridHeight) + 1, long(ground.gridHeight) - 1); ++row) {
        for (long column = std::max(limit(lowX, ground.gridWidth), 0l);
             column <= std::min(limit(highX, ground.gridWidth) + 1, long(ground.gridWidth) - 1); ++column)
            visit(std::size_t(row) * ground.gridWidth + std::size_t(column));
    }
}

class Placer
{
public:
    Placer(const WaterLayout &layout, const PlayfieldGround &ground)
        : m_layout(layout), m_ground(ground), m_group(layout.lakes.size() + layout.rivers.size())
    {
        std::iota(m_group.begin(), m_group.end(), std::size_t(0));
        for (const LaidRiver &river : layout.rivers)
            m_courses.push_back(courseOf(river, ground.cellSize));
        for (const LaidFall &fall : layout.falls)
            m_falls.push_back({&fall, {fall.lip[0], fall.lip[2]}});
    }

    PlacedWater place()
    {
        joinWaters();
        findSources();
        addBodies();
        for (std::size_t i = 0; i < m_courses.size(); ++i) {
            if (!m_courses[i].points.empty())
                addRiver(i);
        }
        for (std::size_t i = 0; i < m_falls.size(); ++i) {
            const std::optional<std::size_t> source = m_sources[i];
            if (source && *source < m_layout.lakes.size() && !m_layout.lakes[*source].standsStill)
                addLakesFall(*source, i);
        }
        for (const Fall &fall : m_falls)
            m_water.falls.push_back({fall.laid->kind, guideOf(fall), fall.laid->flow});
        return std::move(m_water);
    }

private:
    // Lakes and rivers have one numbering: the lakes first.
    std::size_t numberOf(std::size_t river) const { return m_layout.lakes.size() + river; }

    std::size_t groupOf(std::size_t water)
    {
        while (m_group[water] != water)
            water = m_group[water] = m_group[m_group[water]];
        return water;
    }

    std::uint32_t kindOf(std::size_t water) const
    {
        return water < m_layout.lakes.size() ? m_layout.lakes[water].kind
                                             : m_layout.rivers[water - m_layout.lakes.size()].kind;
    }

    // The lake or river that a place at some level is in, or as near to as counts. The nearest river
    // before any lake, as in a lake it begins or ends there.
    std::optional<std::size_t> waterAt(Place place, float level, float reach, std::size_t without) const
    {
        std::optional<std::size_t> found;
        float nearest = std::numeric_limits<float>::infinity();
        for (std::size_t i = 0; i < m_courses.size(); ++i) {
            if (numberOf(i) == without)
                continue;
            const Beside beside = besideOf(m_courses[i], place);
            const float away = std::max({beside.beyond, std::abs(beside.past), 0.0f});
            if (away <= reach && away < nearest && std::abs(beside.level - level) <= NearLevel) {
                nearest = away;
                found = numberOf(i);
            }
        }
        for (std::size_t i = 0; i < m_layout.lakes.size() && !found; ++i) {
            const LaidLake &lake = m_layout.lakes[i];
            if (i != without && lake.outline.size() >= 3 && std::abs(lake.level - level) <= NearLevel
                && distanceTo(lake.outline, place) <= reach)
                found = i;
        }
        return found;
    }

    void joinWaters()
    {
        const auto join = [this](std::size_t water, std::optional<std::size_t> other) {
            if (other && kindOf(water) == kindOf(*other))
                m_group[groupOf(water)] = groupOf(*other);
        };
        for (std::size_t i = 0; i < m_courses.size(); ++i) {
            if (m_courses[i].points.empty())
                continue;
            for (const RiverPath::Point &end : {m_courses[i].points.front(), m_courses[i].points.back()}) {
                // Both, where a river ends in another one that is in a lake there.
                join(numberOf(i), waterAt({end.x, end.z}, end.level, Near, numberOf(i)));
                for (std::size_t lake = 0; lake < m_layout.lakes.size(); ++lake) {
                    const LaidLake &one = m_layout.lakes[lake];
                    if (one.outline.size() >= 3 && std::abs(one.level - end.level) <= NearLevel
                        && distanceTo(one.outline, {end.x, end.z}) <= Near)
                        join(numberOf(i), lake);
                }
            }
        }
    }

    // Whose water runs over each fall: the river's that ends at it, or else that of what is at its lip.
    void findSources()
    {
        m_endsAt.assign(m_courses.size(), std::nullopt);
        for (std::size_t i = 0; i < m_falls.size(); ++i) {
            const Fall &fall = m_falls[i];
            std::optional<std::size_t> source;
            for (std::size_t r = 0; r < m_courses.size() && !source; ++r) {
                if (m_courses[r].points.empty())
                    continue;
                const RiverPath::Point &end = m_courses[r].points.back();
                if (std::abs(fall.along({end.x, end.z})) <= Near + m_ground.cellSize
                    && std::abs(fall.across({end.x, end.z})) <= fall.laid->width / 2 + Near
                    && std::abs(end.level - fall.laid->lip[1]) <= NearLevel) {
                    source = numberOf(r);
                    m_endsAt[r] = i;
                }
            }
            if (!source)
                source = waterAt(fall.lip, fall.laid->lip[1], m_ground.cellSize, m_group.size());
            m_sources.push_back(source);
        }
    }

    float heightAt(std::size_t point) const { return m_ground.heights[point]; }

    // The ground's points that a river has water at, with its level there.
    void addRiversPoints(std::size_t river, std::vector<float> &levels) const
    {
        const std::vector<RiverPath::Point> &points = m_courses[river].points;
        const float step = m_ground.cellSize;
        std::vector<Beside> besides(levels.size());
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            const RiverPath::Point &a = points[i], &b = points[i + 1];
            const float around = std::max(a.left, b.left) + 3 * step;
            visitPoints(m_ground, std::min(a.x, b.x) - around, std::max(a.x, b.x) + around,
                        std::min(a.z, b.z) - around, std::max(a.z, b.z) + around, [&](std::size_t point) {
                            const Beside here = besideStretch(m_courses[river], i, placeOf(m_ground, point));
                            if (here.beyond < besides[point].beyond)
                                besides[point] = here;
                        });
        }
        // Over a fall it ends at the lip. Elsewhere it goes on a little, to the cliff that it comes
        // down from, or into what it runs into.
        const float before = -2 * step, past = m_endsAt[river] ? 0.0f : 2 * step;
        const auto isWet = [&](std::size_t point) {
            const Beside &here = besides[point];
            return here.beyond <= step && here.past >= before && here.past <= past
                    && heightAt(point) < here.level;
        };
        // From its middle out, so that it stays on its side of a bank.
        std::vector<char> isReached(levels.size());
        std::vector<std::size_t> reached;
        for (std::size_t point = 0; point < besides.size(); ++point) {
            if (besides[point].middle <= step && isWet(point)) {
                isReached[point] = 1;
                reached.push_back(point);
            }
        }
        for (std::size_t next = 0; next < reached.size(); ++next) {
            const std::size_t point = reached[next];
            levels[point] = besides[point].level;
            const std::size_t column = point % m_ground.gridWidth, row = point / m_ground.gridWidth;
            const auto reach = [&](bool isThere, std::size_t beside) {
                if (isThere && !isReached[beside] && isWet(beside)) {
                    isReached[beside] = 1;
                    reached.push_back(beside);
                }
            };
            reach(column > 0, point - 1);
            reach(column + 1 < m_ground.gridWidth, point + 1);
            reach(row > 0, point - m_ground.gridWidth);
            reach(row + 1 < m_ground.gridHeight, point + m_ground.gridWidth);
        }
    }

    void addLakesPoints(const LaidLake &lake, std::vector<float> &levels) const
    {
        if (lake.outline.size() < 3)
            return;
        Place low = lake.outline.front(), high = low;
        for (const Place &corner : lake.outline) {
            for (std::size_t axis = 0; axis < 2; ++axis) {
                low[axis] = std::min(low[axis], corner[axis]);
                high[axis] = std::max(high[axis], corner[axis]);
            }
        }
        visitPoints(m_ground, low[0], high[0], low[1], high[1], [&](std::size_t point) {
            if (heightAt(point) < lake.level && isInside(lake.outline, placeOf(m_ground, point)))
                levels[point] = lake.level;
        });
    }

    void addBodies()
    {
        m_bodyOf.resize(m_group.size());
        constexpr float None = std::numeric_limits<float>::quiet_NaN();
        for (std::size_t first = 0; first < m_group.size(); ++first) {
            if (groupOf(first) != first)
                continue;
            std::vector<float> levels(m_ground.heights.size(), None);
            for (std::size_t i = 0; i < m_layout.lakes.size(); ++i) {
                if (groupOf(i) == first)
                    addLakesPoints(m_layout.lakes[i], levels);
            }
            for (std::size_t i = 0; i < m_courses.size(); ++i) { // where it runs through a lake, it's river
                if (groupOf(numberOf(i)) == first && !m_courses[i].points.empty())
                    addRiversPoints(i, levels);
            }
            WaterBody body;
            for (std::size_t water = 0; water < m_group.size(); ++water) {
                if (groupOf(water) == first)
                    m_bodyOf[water] = m_water.bodies.size();
            }
            // Past the lip of a fall its water is falling. The lip is at those of the ground's points
            // that are nearest to it: a ledge must not go dry for being drawn a little too short.
            for (std::size_t i = 0; i < m_falls.size(); ++i) {
                if (!m_sources[i] || groupOf(*m_sources[i]) != first)
                    continue;
                const Fall &fall = m_falls[i];
                const float step = m_ground.cellSize;
                const float around = fall.laid->width / 2 + fall.laid->reach + 4 * step;
                visitPoints(m_ground, fall.lip[0] - around, fall.lip[0] + around, fall.lip[1] - around,
                            fall.lip[1] + around, [&](std::size_t point) {
                                const Place place = placeOf(m_ground, point);
                                const float along = fall.along(place);
                                if (along > step / 2 && along <= fall.laid->reach + 2 * step
                                    && std::abs(fall.across(place)) <= fall.laid->width / 2 + step
                                    && std::abs(levels[point] - fall.laid->lip[1]) <= NearLevel)
                                    levels[point] = None;
                            });
            }
            body.type = kindOf(first);
            body.lowest = std::numeric_limits<float>::infinity();
            body.highest = -body.lowest;
            double sum = 0;
            for (std::size_t point = 0; point < levels.size(); ++point) {
                if (std::isnan(levels[point]))
                    continue;
                body.points.push_back(std::uint32_t(point));
                body.levels.push_back(levels[point]);
                body.lowest = std::min(body.lowest, levels[point]);
                body.highest = std::max(body.highest, levels[point]);
                sum += levels[point];
            }
            if (body.points.empty())
                body.lowest = body.highest = 0;
            else
                body.level = float(sum / double(body.points.size()));
            m_water.bodies.push_back(std::move(body));
        }
    }

    // The node that is at a place, or so near that it's meant. A new one if there's none.
    std::size_t nodeAt(Place place)
    {
        std::vector<RiverNode> &nodes = m_water.network.nodes;
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            if (std::hypot(nodes[i].x - place[0], nodes[i].z - place[1]) <= Near)
                return i;
        }
        nodes.push_back({place[0], place[1]});
        return nodes.size() - 1;
    }

    // Lets the water of a body out over a line across its way: into all the low ground that touches it
    // around there. If any of that were left out, water would race down through the gap.
    std::size_t addSpill(WaterBody &body, Place middle, Place way, float width, float level) const
    {
        const float step = m_ground.cellSize;
        std::vector<std::uint32_t> spill;
        const auto has = [&body](long column, long row, long columns) {
            return column >= 0 && row >= 0 && column < columns
                    && std::ranges::binary_search(body.points, std::uint32_t(row * columns + column));
        };
        const float around = width / 2 + 5 * step;
        visitPoints(m_ground, middle[0] - around, middle[0] + around, middle[1] - around,
                    middle[1] + around, [&](std::size_t point) {
                        const Place place = placeOf(m_ground, point);
                        const float x = place[0] - middle[0], z = place[1] - middle[1];
                        const float along = x * way[0] + z * way[1], across = z * way[0] - x * way[1];
                        const auto columns = long(m_ground.gridWidth);
                        const long column = long(point) % columns, row = long(point) / columns;
                        if (std::abs(along) > 3 * step || std::abs(across) > width / 2 + 2 * step
                            || heightAt(point) >= level || has(column, row, columns))
                            return;
                        bool touches = false;
                        for (long r = row - 1; r <= row + 1; ++r) {
                            for (long c = column - 1; c <= column + 1; ++c)
                                touches = touches || has(c, r, columns);
                        }
                        if (touches)
                            spill.push_back(std::uint32_t(point));
                    });
        body.spills.push_back(std::move(spill));
        body.spillsInto.push_back(std::nullopt);
        body.spillLevels.push_back(level);
        return body.spills.size() - 1;
    }

    // How fast a fall's water has to leave for as much as is stated to come over its lip. The cells
    // that it leaves run along the ground's grid: over a slanted lip, water leaves on both sides.
    float leavesAt(const Fall &fall) const
    {
        const std::vector<LipFlow> flow = standingFlow(guideOf(fall), m_ground);
        const double section = dischargeOf(flow) / std::max(speedOf(flow), 0.01f);
        const float slant = std::abs(fall.laid->way[0]) + std::abs(fall.laid->way[1]);
        return std::clamp(float(fall.laid->flow / std::max(section * slant, 0.1)), Slowest, Fastest);
    }

    void addRiver(std::size_t river)
    {
        const LaidRiver &laid = m_layout.rivers[river];
        const RiverPath::Point end = m_courses[river].points.back();
        RiverPath reach;
        reach.body = m_bodyOf[numberOf(river)];
        reach.points = m_courses[river].points;
        reach.from = nodeAt({reach.points.front().x, reach.points.front().z});
        reach.to = nodeAt({end.x, end.z});
        const float section = std::max(sectionOf(reach, m_ground, std::numeric_limits<float>::max()), 0.1f);
        reach.speed = std::clamp(laid.flow / section, Slowest, Fastest);
        WaterBody &body = m_water.bodies[reach.body];
        const float step = m_ground.cellSize;
        if (m_endsAt[river]) {
            const Fall &fall = m_falls[*m_endsAt[river]];
            reach.end = RiverPath::End::Drop;
            reach.drop = fall.laid->drop;
            reach.leaves = leavesAt(fall);
            reach.spill = addSpill(body, fall.lip, fall.laid->way, fall.laid->width, fall.laid->lip[1]);
        } else if (laid.runsOut) {
            reach.end = RiverPath::End::Edge;
            for (std::size_t i = 0; i < body.points.size(); ++i) {
                const Place place = placeOf(m_ground, body.points[i]);
                const float x = place[0] - end.x, z = place[1] - end.z;
                if (x * end.way[0] + z * end.way[1] > -step
                    && std::hypot(x, z) <= end.left + 2 * step)
                    reach.edge.push_back(i);
            }
        } else if (const auto into = waterBelow(river)) {
            reach.end = RiverPath::End::Drop;
            reach.into = m_bodyOf[*into];
            reach.leaves = reach.speed;
            reach.spill = addSpill(body, {end.x, end.z}, end.way, 2 * end.left, end.level);
        }
        m_water.network.reaches.push_back(std::move(reach));
    }

    // The water of another body that a river ends over.
    std::optional<std::size_t> waterBelow(std::size_t river)
    {
        const RiverPath::Point &end = m_courses[river].points.back();
        const std::size_t own = groupOf(numberOf(river));
        for (std::size_t i = 0; i < m_courses.size(); ++i) {
            const Beside beside = besideOf(m_courses[i], {end.x, end.z});
            if (groupOf(numberOf(i)) != own && beside.beyond <= Near && std::abs(beside.past) <= Near
                && beside.level <= end.level + NearLevel)
                return numberOf(i);
        }
        for (std::size_t i = 0; i < m_layout.lakes.size(); ++i) {
            const LaidLake &lake = m_layout.lakes[i];
            if (groupOf(i) != own && lake.outline.size() >= 3 && lake.level <= end.level + NearLevel
                && distanceTo(lake.outline, {end.x, end.z}) <= Near)
                return i;
        }
        return std::nullopt;
    }

    // Leads a lake's water to a fall at its shore: a short reach that ends there, as wide as its lip.
    void addLakesFall(std::size_t lake, std::size_t number)
    {
        const Fall &fall = m_falls[number];
        RiverPath reach;
        reach.body = m_bodyOf[lake];
        reach.end = RiverPath::End::Drop;
        reach.drop = fall.laid->drop;
        reach.leaves = leavesAt(fall);
        reach.spill = addSpill(m_water.bodies[reach.body], fall.lip, fall.laid->way, fall.laid->width,
                               fall.laid->lip[1]);
        constexpr int Before = 2; // of the ground's cells
        for (int i = Before; i >= 0; --i) {
            RiverPath::Point point;
            point.x = fall.lip[0] - fall.laid->way[0] * float(i) * m_ground.cellSize;
            point.z = fall.lip[1] - fall.laid->way[1] * float(i) * m_ground.cellSize;
            point.level = m_layout.lakes[lake].level;
            point.way = fall.laid->way;
            point.left = point.right = fall.laid->width / 2;
            reach.points.push_back(point);
        }
        // Nodes of its own: no river comes to it.
        std::vector<RiverNode> &nodes = m_water.network.nodes;
        reach.from = nodes.size();
        nodes.push_back({reach.points.front().x, reach.points.front().z});
        reach.to = nodes.size();
        nodes.push_back({fall.lip[0], fall.lip[1]});
        m_water.network.reaches.push_back(std::move(reach));
    }

    FallGuide guideOf(const Fall &fall) const
    {
        const LaidFall &laid = *fall.laid;
        FallGuide guide;
        guide.way = laid.way;
        const float lip = fall.lip[0] * laid.way[0] + fall.lip[1] * laid.way[1];
        const float middle = fall.lip[1] * laid.way[0] - fall.lip[0] * laid.way[1];
        const float left = middle - laid.width / 2, right = middle + laid.width / 2;
        const float reach = std::max(laid.reach, 0.1f);
        constexpr int Steps = 8;
        for (int i = 0; i <= Steps; ++i) { // the curve that something thrown out falls in
            const float out = float(i) / Steps;
            guide.profile.push_back({lip + reach * out, laid.lip[1] - laid.drop * out * out});
        }
        guide.widths = {{lip, left, right}, {lip + reach, left, right}};
        // The water that it lands in, if there is some.
        const float bottom = laid.lip[1] - laid.drop;
        const Place foot{fall.lip[0] + laid.way[0] * laid.reach, fall.lip[1] + laid.way[1] * laid.reach};
        float nearest = 2 * m_ground.cellSize + laid.width / 2;
        for (const WaterBody &body : m_water.bodies) {
            for (std::size_t i = 0; i < body.points.size(); ++i) {
                const Place place = placeOf(m_ground, body.points[i]);
                const float distance = std::hypot(place[0] - foot[0], place[1] - foot[1]);
                if (distance < nearest && body.levels[i] < laid.lip[1] - laid.drop / 2) {
                    nearest = distance;
                    guide.poolLevel = bottom;
                }
            }
        }
        return guide;
    }

    const WaterLayout &m_layout;
    const PlayfieldGround &m_ground;
    std::vector<Course> m_courses; // of each river; without points if it has no length
    std::vector<Fall> m_falls;
    std::vector<std::size_t> m_group; // of each water: another one of the same body, or itself
    std::vector<std::size_t> m_bodyOf; // of each water
    std::vector<std::optional<std::size_t>> m_sources; // of each fall: the water it takes its own from
    std::vector<std::optional<std::size_t>> m_endsAt; // of each river: the fall that it ends at
    PlacedWater m_water;
};

} // namespace

PlacedWater placeWater(const WaterLayout &layout, const PlayfieldGround &ground)
{
    return Placer(layout, ground).place();
}

std::vector<WaterTriangle> trianglesOf(const PlacedWater &water, const PlayfieldGround &ground)
{
    constexpr float SameLevel = 0.25f; // metres
    std::vector<WaterTriangle> triangles;
    using Corner = std::array<float, 3>;
    const auto add = [&triangles](std::uint32_t type, Corner a, Corner b, Corner c, Corner d) {
        triangles.push_back({type, {a, b, c}});
        triangles.push_back({type, {a, c, d}});
    };
    const float half = ground.cellSize / 2;
    for (const WaterBody &body : water.bodies) {
        // One piece for each stretch of points in a row at about one level, up to halfway to the next
        // points. The body has them row by row.
        for (std::size_t first = 0; first < body.points.size();) {
            std::size_t last = first;
            while (last + 1 < body.points.size() && body.points[last + 1] == body.points[last] + 1
                   && body.points[last + 1] % ground.gridWidth != 0
                   && std::abs(body.levels[last + 1] - body.levels[first]) <= SameLevel)
                ++last;
            const Place from = placeOf(ground, body.points[first]), to = placeOf(ground, body.points[last]);
            const float level = body.levels[first], end = body.levels[last];
            add(body.type, {from[0] - half, level, from[1] - half}, {to[0] + half, end, to[1] - half},
                {to[0] + half, end, to[1] + half}, {from[0] - half, level, from[1] + half});
            first = last + 1;
        }
    }
    for (const PlacedWater::Fall &fall : water.falls) {
        const auto at = [&fall](std::size_t place, float across) -> Corner {
            const auto &[along, height] = fall.guide.profile[place];
            return {fall.guide.way[0] * along - fall.guide.way[1] * across, height,
                    fall.guide.way[1] * along + fall.guide.way[0] * across};
        };
        const FallGuide::Width &wide = fall.guide.widths.front();
        const std::size_t foot = fall.guide.profile.size() - 1;
        add(fall.kind | 1u, at(0, wide.left), at(0, wide.right), at(foot, wide.right), at(foot, wide.left));
    }
    return triangles;
}

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#include "lava_surface.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <utility>

namespace neweden {

namespace {

using Point = std::array<float, 3>;
using Way = std::array<float, 2>;

constexpr float Bend = 4; // metres before and after a crease that are rounded
constexpr float Join = 11; // metres that a fall's look reaches into a pool
constexpr float Splash = 9; // metres that a fall churns up the pool it lands in
constexpr float LevelReach = 2; // metres between a pool and the end of a fall that joins it
constexpr float Beside = 2.5f; // metres beside a fall in which its bend fades out
constexpr float Overhang = 8; // metres that a pool may reach out over the fall that leaves it
constexpr float SmallestSide = 2; // metres, of the triangles at a crease
constexpr float Coarsening = 0.5f; // a side's length for each metre from it
constexpr int MostSplits = 16;

float smooth(float value)
{
    const float t = std::clamp(value, 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

// One fall, seen from the side: how high it is for each metre along the way it runs.
class Fall
{
public:
    Fall(const Way &way, std::span<const Point> corners) : m_way(way)
    {
        for (const Point &corner : corners) {
            const auto [along, across] = onto(corner);
            m_profile.emplace_back(along, corner[1]);
            m_left = std::min(m_left, across);
            m_right = std::max(m_right, across);
        }
        std::ranges::sort(m_profile);
        // Corners that lie side by side are one point of the profile.
        std::vector<std::pair<float, float>> merged;
        float count = 0;
        for (const auto &[along, height] : m_profile) {
            if (!merged.empty() && along - merged.back().first < 0.5f) {
                merged.back().second = (merged.back().second * count + height) / (count + 1);
                ++count;
            } else {
                merged.emplace_back(along, height);
                count = 1;
            }
        }
        m_profile = std::move(merged);
    }

    const Way &way() const { return m_way; }
    float top() const { return m_profile.front().second; }
    float foot() const { return m_profile.back().second; }

    std::array<Point, 2> footLine() const
    {
        // Where it meets the pool once it's rounded, or its own bulge would hide what burns there.
        const float along = m_profile.back().first + Bend * 0.4f;
        const float high = rounded(along);
        const auto at = [&](float across) {
            return Point{m_way[0] * along - m_way[1] * across, high,
                         m_way[1] * along + m_way[0] * across};
        };
        return {at(m_left), at(m_right)};
    }

    // How far along the way a place is, and how far to its side.
    std::pair<float, float> onto(const Point &place) const
    {
        return {place[0] * m_way[0] + place[2] * m_way[1], place[2] * m_way[0] - place[0] * m_way[1]};
    }

    float beside(float across) const { return std::max({m_left - across, across - m_right, 0.0f}); }
    float before(float along) const { return m_profile.front().first - along; }
    float beyond(float along) const { return along - m_profile.back().first; }

    // How far a place is from it across the map.
    float distance(const Point &place) const
    {
        const auto [along, across] = onto(place);
        return std::hypot(std::max({before(along), beyond(along), 0.0f}), beside(across));
    }

    float distanceToTop(const Point &place) const
    {
        const auto [along, across] = onto(place);
        return std::hypot(before(along), beside(across));
    }

    float distanceToFoot(const Point &place) const
    {
        const auto [along, across] = onto(place);
        return std::hypot(beyond(along), beside(across));
    }

    float distanceToCrease(const Point &place) const
    {
        const float along = onto(place).first;
        float least = std::numeric_limits<float>::infinity();
        for (const auto &[crease, height] : m_profile)
            least = std::min(least, std::abs(along - crease));
        return least;
    }

    // How much lava at a place looks like it: from 0 in the pool above to 1 some way down it, and
    // back to 0 in the pool below.
    float share(const Point &place) const
    {
        const auto [along, across] = onto(place);
        const float length = m_profile.back().first - m_profile.front().first;
        const float down = Join + std::min(Join, length * 0.6f);
        return smooth((Join - before(along)) / down) * (1 - smooth(beyond(along) / Join))
                * (1 - smooth(beside(across) / Join));
    }

    // How much it churns the lava up at a place: most at its foot, farther out into the pool than
    // up the fall.
    float splash(const Point &place) const
    {
        const auto [along, across] = onto(place);
        const float out = beyond(along);
        return 1 - smooth(std::hypot(out / (out < 0 ? Splash * 0.6f : Splash),
                                     beside(across) / (Splash * 0.6f)));
    }

    // Its height, which goes on level before its top and beyond its foot.
    float height(float along) const
    {
        const auto next = std::ranges::upper_bound(m_profile, along, {},
                                                   &std::pair<float, float>::first);
        if (next == m_profile.begin())
            return m_profile.front().second;
        if (next == m_profile.end())
            return m_profile.back().second;
        const auto &[from, high] = *(next - 1);
        const auto &[to, low] = *next;
        return high + (low - high) * (along - from) / (to - from);
    }

    // The same with its creases rounded: the average around a place, which counts most nearby.
    float rounded(float along) const
    {
        constexpr int Steps = 8;
        float sum = 0;
        float weights = 0;
        for (int i = -Steps; i <= Steps; ++i) {
            const float weight = 1 - std::abs(float(i)) / float(Steps + 1);
            sum += weight * height(along + Bend * float(i) / float(Steps));
            weights += weight;
        }
        return sum / weights;
    }

private:
    Way m_way;
    std::vector<std::pair<float, float>> m_profile; // metres along the way, and the height there
    float m_left = std::numeric_limits<float>::infinity();
    float m_right = -std::numeric_limits<float>::infinity();
};

// Every lava fall, under its number from findFalls().
std::map<std::size_t, Fall> lavaFalls(std::span<const WaterTriangle> water,
                                      const std::vector<std::size_t> &numbers)
{
    const std::vector<Way> ways = flowDirections(water);
    std::map<std::size_t, std::vector<Point>> corners;
    for (std::size_t i = 0; i < water.size(); ++i) {
        if (water[i].type == StillLiquid::Lava + 1 && ways[i] != Way{0, 0})
            corners[numbers[i]].insert(corners[numbers[i]].end(), water[i].corners.begin(),
                                       water[i].corners.end());
    }
    std::map<std::size_t, Fall> falls;
    for (const auto &[number, points] : corners)
        falls.emplace(number, Fall(ways[number], points));
    return falls;
}

class SurfaceBuilder
{
public:
    explicit SurfaceBuilder(std::span<const WaterTriangle> water)
    {
        const std::vector<std::size_t> falls = findFalls(water);
        std::map<std::size_t, std::size_t> numbers;
        for (auto &[number, fall] : lavaFalls(water, falls)) {
            numbers[number] = m_falls.size();
            m_falls.push_back(fall);
        }
        for (std::size_t i = 0; i < water.size(); ++i) {
            if (water[i].type == StillLiquid::Lava) {
                add(water[i].corners, {}, 0);
            } else if (water[i].type == StillLiquid::Lava + 1) {
                const auto number = numbers.find(falls[i]);
                add(water[i].corners,
                    number == numbers.end() ? std::nullopt : std::optional(number->second), 0);
            }
        }
    }

    std::vector<LavaCorner> take() { return std::move(m_corners); }

private:
    // Whether a pool at this height lies at the fall's top, or at its foot.
    static bool isAtTop(const Fall &fall, float level)
    {
        return std::abs(level - fall.top()) < LevelReach;
    }
    static bool isAtFoot(const Fall &fall, float level)
    {
        return std::abs(level - fall.foot()) < LevelReach;
    }

    // How far a place in a pool, or on this fall, is from a crease that will be rounded.
    float distanceToCrease(const Point &place, const Fall *on) const
    {
        if (on)
            return on->distanceToCrease(place);
        float least = std::numeric_limits<float>::infinity();
        for (const Fall &fall : m_falls) {
            if (isAtTop(fall, place[1]))
                least = std::min(least, fall.distanceToTop(place));
            if (isAtFoot(fall, place[1]))
                least = std::min(least, fall.distanceToFoot(place));
        }
        return least;
    }

    // It only looks at the side itself, so both triangles that share one split it alike.
    bool isTooLong(const Point &a, const Point &b, const Fall *on) const
    {
        const float length = std::hypot(b[0] - a[0], b[1] - a[1], b[2] - a[2]);
        if (length <= SmallestSide)
            return false;
        float distance = std::numeric_limits<float>::infinity();
        for (const float part : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f})
            distance = std::min(distance, distanceToCrease({std::lerp(a[0], b[0], part),
                                                            std::lerp(a[1], b[1], part),
                                                            std::lerp(a[2], b[2], part)}, on));
        return length > SmallestSide + Coarsening * std::max(distance - Bend, 0.0f);
    }

    // Splits the triangle until it can bend, and adds the pieces.
    void add(const std::array<Point, 3> &corners, std::optional<std::size_t> fall, int splits)
    {
        std::array<bool, 3> split{}; // the side from each corner to the next one
        for (std::size_t i = 0; i < 3 && splits < MostSplits; ++i)
            split[i] = isTooLong(corners[i], corners[(i + 1) % 3],
                                 fall ? &m_falls[*fall] : nullptr);
        const auto count = std::ranges::count(split, true);
        if (count == 0) {
            for (const Point &corner : corners)
                m_corners.push_back(fall ? onFall(corner, m_falls[*fall]) : inPool(corner));
            return;
        }
        std::array<Point, 3> middles;
        for (std::size_t i = 0; i < 3; ++i) {
            for (std::size_t axis = 0; axis < 3; ++axis)
                middles[i][axis] = (corners[i][axis] + corners[(i + 1) % 3][axis]) / 2;
        }
        const auto piece = [&](const Point &a, const Point &b, const Point &c) {
            add({a, b, c}, fall, splits + 1);
        };
        if (count == 3) {
            piece(corners[0], middles[0], middles[2]);
            piece(middles[0], corners[1], middles[1]);
            piece(middles[2], middles[1], corners[2]);
            piece(middles[0], middles[1], middles[2]);
            return;
        }
        // Turned so that the side that differs from the others comes first.
        const std::size_t first = std::size_t(std::ranges::find(split, count == 1) - split.begin());
        const Point &a = corners[first];
        const Point &b = corners[(first + 1) % 3];
        const Point &c = corners[(first + 2) % 3];
        if (count == 1) {
            piece(a, middles[first], c);
            piece(middles[first], b, c);
        } else {
            const Point &beyondB = middles[(first + 1) % 3];
            const Point &beyondC = middles[(first + 2) % 3];
            piece(a, b, beyondB);
            piece(a, beyondB, beyondC);
            piece(beyondC, beyondB, c);
        }
    }

    // The way the surface faces where it falls this much for each metre along the way.
    static Point normalOf(const Way &way, float steepness)
    {
        const float length = std::hypot(steepness, 1.0f);
        return {way[0] * steepness / length, 1 / length, way[1] * steepness / length};
    }

    static float steepnessAt(const Fall &fall, float along)
    {
        constexpr float Step = 0.5f;
        return (fall.rounded(along - Step) - fall.rounded(along + Step)) / (2 * Step);
    }

    static LavaCorner onFall(const Point &place, const Fall &fall)
    {
        const float along = fall.onto(place).first;
        LavaCorner corner;
        corner.place = {place[0], place[1] + fall.rounded(along) - fall.height(along), place[2]};
        corner.normal = normalOf(fall.way(), steepnessAt(fall, along));
        corner.way = fall.way();
        corner.fall = fall.share(place);
        corner.splash = fall.splash(place);
        return corner;
    }

    LavaCorner inPool(const Point &place) const
    {
        LavaCorner corner;
        corner.place = place;
        for (const Fall &fall : m_falls) {
            const auto [along, across] = fall.onto(place);
            const bool atTop = isAtTop(fall, place[1]) && fall.before(along) > -Overhang;
            const bool atFoot = isAtFoot(fall, place[1]);
            if ((!atTop && !atFoot) || fall.distance(place) >= Join * 1.5f)
                continue;
            if (atFoot)
                corner.splash = std::max(corner.splash, fall.splash(place));
            const float share = fall.share(place);
            if (share < corner.fall)
                continue;
            corner.fall = share;
            corner.way = fall.way(); // a little farther than its look, or it would fade to nothing
            const float bent = 1 - smooth(fall.beside(across) / Beside);
            float height = place[1];
            if (atTop) // it hangs over the fall no longer
                height = std::min(height, height + fall.height(along) - fall.top());
            height += fall.rounded(along) - fall.height(along);
            corner.place[1] = std::lerp(place[1], height, bent);
            corner.normal = normalOf(fall.way(), steepnessAt(fall, along) * bent);
        }
        return corner;
    }

    std::vector<Fall> m_falls;
    std::vector<LavaCorner> m_corners;
};

} // namespace

std::vector<LavaCorner> buildLavaSurface(std::span<const WaterTriangle> water)
{
    return SurfaceBuilder(water).take();
}

std::vector<std::array<std::array<float, 3>, 2>> findLavaFallFeet(
        std::span<const WaterTriangle> water)
{
    std::vector<WaterTriangle> pools;
    std::ranges::copy_if(water, std::back_inserter(pools), [](const WaterTriangle &triangle) {
        return triangle.type == StillLiquid::Lava;
    });
    std::vector<std::array<Point, 2>> feet;
    for (const auto &[number, fall] : lavaFalls(water, findFalls(water))) {
        const std::array<Point, 2> foot = fall.footLine();
        const float x = (foot[0][0] + foot[1][0]) / 2 + fall.way()[0] * 2;
        const float z = (foot[0][2] + foot[1][2]) / 2 + fall.way()[1] * 2;
        const std::optional<float> level = stillLevelAt(pools, x, z);
        if (level && std::abs(*level - fall.foot()) < LevelReach)
            feet.push_back(foot);
    }
    return feet;
}

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#include "liquid_shape.h"

#include "fall_stream.h"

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
constexpr float WholeFall = 12; // metres high; those above and the sides below shrink for lower ones
constexpr float SmallestScale = 0.12f;
constexpr float LevelReach = 2;// metres between a pool and the end of a fall that joins it
constexpr float Beside = 2.5f; // metres beside a fall in which its bend fades out
constexpr float Overhang = 8; // metres that a pool may reach out over the fall that leaves it
constexpr float SmallestSide = 2; // metres, of the triangles at a crease
constexpr float Coarsening = 0.5f; // a side's length for each metre from it
constexpr int MostSplits = 16;
constexpr float Film = 0.4f; // metres that a fall is lifted above ground that would hide it
constexpr float FilmSlope = 0.2f; // it's lifted this much less for each metre that it lies deeper
constexpr float FilmEnd = 3; // metres from a fall's foot in which that fades out
constexpr float Gathering = 9; // metres below the lip in which a fall narrows to its channel
constexpr float Steep = 0.25f; // metres that still water rises for each metre before it falls

float smooth(float value)
{
    const float t = std::clamp(value, 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

// One fall, seen from the side: how high it is for each metre along the way it runs.
class Fall
{
public:
    // Takes the corners of its triangles, three for each. The ground may be null.
    Fall(const Way &way, std::span<const Point> corners, const PlayfieldGround *ground)
        : m_way(way)
    {
        Side whole{0, std::numeric_limits<float>::infinity(),
                   -std::numeric_limits<float>::infinity()};
        for (const Point &corner : corners) {
            const auto [along, across] = onto(corner);
            m_profile.emplace_back(along, corner[1]);
            whole.left = std::min(whole.left, across);
            whole.right = std::max(whole.right, across);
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
        if (ground) {
            m_scale = std::clamp((top() - foot()) / WholeFall, SmallestScale, 1.0f);
            findSides(corners, *ground, whole);
        }
        if (m_sides.empty())
            m_sides.push_back(whole);
    }

    // Some falls go on below the pool that they run into. Ends it where it meets the water.
    void endAt(float level)
    {
        while (m_profile.size() > 2 && m_profile[m_profile.size() - 2].second <= level)
            m_profile.pop_back();
        const auto &[from, high] = m_profile[m_profile.size() - 2];
        auto &[to, low] = m_profile.back();
        if (high <= level || low >= level)
            return;
        to = from + (to - from) * (high - level) / (high - low);
        low = level;
        m_scale = std::clamp((top() - foot()) / WholeFall, SmallestScale, 1.0f);
    }

    // Lets the water find its own way down if the ground lies close below the fall, instead of
    // rocks that are models, or a pipe. Takes the same corners as before.
    void followGround(std::span<const Point> corners, const PlayfieldGround &ground)
    {
        constexpr float Lowest = 4; // metres high
        if (top() - foot() < Lowest || !isNearGround(corners, ground))
            return;
        FallCourse course{m_way, m_profile.front().first, m_profile.back().first};
        course.left = course.lipLeft = std::numeric_limits<float>::infinity();
        course.right = course.lipRight = -std::numeric_limits<float>::infinity();
        course.top = top();
        course.foot = foot();
        for (const Point &corner : corners) {
            const float across = onto(corner).second;
            course.left = std::min(course.left, across);
            course.right = std::max(course.right, across);
            if (corner[1] > top() - LevelReach) {
                course.lipLeft = std::min(course.lipLeft, across);
                course.lipRight = std::max(course.lipRight, across);
            }
        }
        m_stream = findFallStream(ground, course);
        if (!m_stream)
            return;
        // It ends where the water reaches the pool's level.
        while (m_profile.size() > 2 && m_profile[m_profile.size() - 2].first >= m_stream->landing)
            m_profile.pop_back();
        m_profile.back().first = m_stream->landing;
        m_toPool = std::max(course.end - m_stream->landing, 0.0f);
        m_sides.clear();
        for (std::size_t row = 0; row < m_stream->rows; ++row) {
            const float along = m_stream->begin + float(row) * m_stream->step;
            if (const auto sides = m_stream->sidesOf(row); sides && along <= m_stream->landing)
                m_sides.push_back({along, sides->first, sides->second});
        }
    }

    const std::optional<FallStream> &stream() const { return m_stream; }
    float toPool() const { return m_toPool; } // metres from its end to where the game's fall ends

    const Way &way() const { return m_way; }
    float top() const { return m_profile.front().second; }
    float foot() const { return m_profile.back().second; }
    float scale() const { return m_scale; }
    float lift() const { return rounded(m_profile.back().first) - foot(); } // of the pool, there

    std::array<Point, 2> footLine() const
    {
        // Where it meets the pool once it's rounded, or its own bulge would hide what splashes there.
        const float along = m_profile.back().first + Bend * m_scale * 0.4f;
        const float high = rounded(along);
        const auto at = [&](float across) {
            return Point{m_way[0] * along - m_way[1] * across, high,
                         m_way[1] * along + m_way[0] * across};
        };
        return {at(m_sides.back().left), at(m_sides.back().right)};
    }

    // How far along the way a place is, and how far to its side.
    std::pair<float, float> onto(const Point &place) const
    {
        return {place[0] * m_way[0] + place[2] * m_way[1], place[2] * m_way[0] - place[0] * m_way[1]};
    }

    // The place on its lip that lies this far to the side.
    Point lipAt(float across) const
    {
        const float along = m_profile.front().first;
        return {m_way[0] * along - m_way[1] * across, top(), m_way[1] * along + m_way[0] * across};
    }

    // What its particles follow. The pool level is filled in by the caller.
    FallGuide guide() const
    {
        FallGuide guide{m_way, {}, {}, std::nullopt};
        for (const auto &[along, height] : m_profile)
            guide.profile.push_back({along, height});
        for (const Side &side : m_sides)
            guide.widths.push_back({side.along, side.left, side.right});
        return guide;
    }

    float beside(float along, float across) const
    {
        const auto next = std::ranges::upper_bound(m_sides, along, {}, &Side::along);
        Side side = next == m_sides.end() ? m_sides.back() : *next;
        if (next != m_sides.begin() && next != m_sides.end()) {
            const Side &last = *(next - 1);
            const float part = (along - last.along) / (next->along - last.along);
            side.left = std::lerp(last.left, next->left, part);
            side.right = std::lerp(last.right, next->right, part);
        }
        return std::max({side.left - across, across - side.right, 0.0f});
    }
    float before(float along) const { return m_profile.front().first - along; }
    float beyond(float along) const { return along - m_profile.back().first; }

    // How far a place is from it across the map.
    float distance(const Point &place) const
    {
        const auto [along, across] = onto(place);
        return std::hypot(std::max({before(along), beyond(along), 0.0f}), beside(along, across));
    }

    float distanceToTop(const Point &place) const
    {
        const auto [along, across] = onto(place);
        return std::hypot(before(along), beside(along, across));
    }

    float distanceToFoot(const Point &place) const
    {
        const auto [along, across] = onto(place);
        return std::hypot(beyond(along), beside(along, across));
    }

    float distanceToCrease(const Point &place) const
    {
        const float along = onto(place).first;
        float least = std::numeric_limits<float>::infinity();
        for (const auto &[crease, height] : m_profile)
            least = std::min(least, std::abs(along - crease));
        return least;
    }

    // How much the liquid at a place looks like it: from 0 in the pool above to 1 some way down it, and
    // back to 0 in the pool below.
    float share(const Point &place) const
    {
        const auto [along, across] = onto(place);
        const float length = m_profile.back().first - m_profile.front().first;
        const float join = Join * m_scale;
        const float down = join + std::min(join, length * 0.6f);
        return smooth((join - before(along)) / down) * (1 - smooth(beyond(along) / join))
                * (1 - smooth(beside(along, across) / (m_stream ? join * 0.35f : join)));
    }

    // How much it churns the liquid up at a place: most at its foot, farther out into the pool than
    // up the fall.
    float splash(const Point &place) const
    {
        const auto [along, across] = onto(place);
        const float out = beyond(along);
        const float splash = Splash * m_scale;
        return 1 - smooth(std::hypot(out / (out < 0 ? splash * 0.6f : splash),
                                     beside(along, across) / (splash * 0.6f)));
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
            sum += weight * height(along + Bend * m_scale * float(i) / float(Steps));
            weights += weight;
        }
        return sum / weights;
    }

private:
    struct Side
    {
        float along;
        float left;
        float right;
    };

    bool isNearGround(std::span<const Point> corners, const PlayfieldGround &ground) const
    {
        constexpr float Near = 4.5f; // metres
        constexpr int Parts = 12; // of each side
        std::size_t seen = 0;
        std::size_t near = 0;
        for (std::size_t i = 0; i + 2 < corners.size(); i += 3) {
            for (int b = 0; b <= Parts; ++b) {
                for (int c = 0; b + c <= Parts; ++c) {
                    const float toB = float(b) / Parts;
                    const float toC = float(c) / Parts;
                    Point place;
                    for (std::size_t axis = 0; axis < 3; ++axis)
                        place[axis] = corners[i][axis] * (1 - toB - toC)
                                + corners[i + 1][axis] * toB + corners[i + 2][axis] * toC;
                    const float above = place[1] - groundHeightAt(ground, place[0], place[2]);
                    if (above < 0)
                        continue; // what is buried says nothing
                    ++seen;
                    near += above < Near;
                }
            }
        }
        return near * 10 > seen * 7;
    }

    // Finds the widest part that lies above the ground, in rows across the fall. Close to the lip and
    // the foot the pools' own hollows would make it look wider, so those get the nearest row's.
    void findSides(std::span<const Point> corners, const PlayfieldGround &ground, const Side &whole)
    {
        constexpr float Step = 0.5f; // metres across
        constexpr int Rows = 7;
        const float top = m_profile.front().first;
        const float length = m_profile.back().first - top;
        if (length <= 0)
            return;
        // Below the ground it still runs over it, see SurfaceBuilder::aboveGround().
        const float deepest = Film / FilmSlope * std::hypot((this->top() - foot()) / length, 1.0f);
        for (int row = 0; row < Rows; ++row) {
            const float along = top + length * std::lerp(0.2f, 0.8f, float(row) / float(Rows - 1));
            Side widest{along, 0, 0};
            float began = whole.left;
            for (float across = whole.left; across <= whole.right; across += Step) {
                const float x = m_way[0] * along - m_way[1] * across;
                const float z = m_way[1] * along + m_way[0] * across;
                bool isWet = false;
                for (std::size_t i = 0; i + 2 < corners.size() && !isWet; i += 3)
                    isWet = distanceTo({0, {corners[i], corners[i + 1], corners[i + 2]}}, x, z) == 0;
                if (!isWet || groundHeightAt(ground, x, z) >= height(along) + deepest)
                    began = across + Step;
                else if (across - began > widest.right - widest.left)
                    widest = {along, began, across};
            }
            if (widest.right > widest.left)
                m_sides.push_back(widest);
        }
    }

    Way m_way;
    std::vector<std::pair<float, float>> m_profile; // metres along the way, and the height there
    std::vector<Side> m_sides; // where it begins and ends across, from its top to its foot
    std::optional<FallStream> m_stream; // only if it follows the ground
    float m_toPool = 0;
    float m_scale = 1; // of all that is rounded and joined, smaller for a low fall
};

// The number of each triangle's fall. With the ground, a fall around a cliff is several.
std::vector<std::size_t> fallNumbers(std::span<const WaterTriangle> water,
                                     const PlayfieldGround *ground)
{
    constexpr float Alike = 0.8f; // about 37 degrees
    return ground ? findFalls(water, Alike) : findFalls(water);
}

// Whether a liquid can mix with this kind of still one: any water with another, but not with lava.
bool mixes(std::uint32_t type, std::uint32_t still)
{
    return ((type & ~1u) == StillLiquid::Lava) == (still == StillLiquid::Lava);
}

// A place a little beyond the middle of a fall's foot, where its pool would be.
Point beyondFoot(const Fall &fall)
{
    const std::array<Point, 2> foot = fall.footLine();
    const float beyond = fall.toPool() + 2;
    return {(foot[0][0] + foot[1][0]) / 2 + fall.way()[0] * beyond, foot[0][1],
            (foot[0][2] + foot[1][2]) / 2 + fall.way()[1] * beyond};
}

// Every fall that can run into or out of a pool of this kind, under its number from fallNumbers().
std::map<std::size_t, Fall> fallsOf(std::span<const WaterTriangle> water, std::uint32_t still,
                                    const std::vector<std::size_t> &numbers,
                                    const PlayfieldGround *ground)
{
    const std::vector<Way> ways = flowDirections(water, numbers);
    std::map<std::size_t, std::vector<Point>> corners;
    for (std::size_t i = 0; i < water.size(); ++i) {
        if ((water[i].type & 1) && mixes(water[i].type, still) && ways[i] != Way{0, 0})
            corners[numbers[i]].insert(corners[numbers[i]].end(), water[i].corners.begin(),
                                       water[i].corners.end());
    }
    std::map<std::size_t, Fall> falls;
    for (const auto &[number, points] : corners) {
        Fall &fall = falls.emplace(number, Fall(ways[number], points, ground)).first->second;
        if (!ground)
            continue;
        const Point foot = beyondFoot(fall);
        const std::optional<float> level = stillLevelAt(water, foot[0], foot[2]);
        if (level && *level > fall.foot() && *level < fall.top())
            fall.endAt(*level);
        fall.followGround(points, *ground);
    }
    return falls;
}

class SurfaceBuilder
{
public:
    SurfaceBuilder(std::span<const WaterTriangle> water, std::uint32_t still,
                   const PlayfieldGround *ground)
        : m_ground(ground)
    {
        const std::vector<std::size_t> falls = fallNumbers(water, ground);
        std::map<std::size_t, std::size_t> numbers;
        for (auto &[number, fall] : fallsOf(water, still, falls, ground)) {
            numbers[number] = m_falls.size();
            m_falls.push_back(fall);
        }
        for (std::size_t i = 0; i < water.size(); ++i) {
            if (water[i].type == still) {
                add(water[i].corners, {}, 0);
            } else if (water[i].type == still + 1) {
                const auto number = numbers.find(falls[i]);
                if (number == numbers.end())
                    add(water[i].corners, {}, 0);
                else if (!m_falls[number->second].stream())
                    add(water[i].corners, number->second, 0);
            }
        }
        for (const auto &[number, fall] : numbers) {
            if (water[number].type == still + 1 && m_falls[fall].stream())
                addStream(m_falls[fall], *m_falls[fall].stream(), water);
        }
    }

    std::vector<LiquidCorner> take() { return std::move(m_corners); }

private:
    // Whether a pool at this height lies at the fall's top, or at its foot.
    static bool isAtTop(const Fall &fall, float level)
    {
        return std::abs(level - fall.top()) < levelReach(fall);
    }
    static bool isAtFoot(const Fall &fall, float level)
    {
        return std::abs(level - fall.foot()) < levelReach(fall);
    }
    static float levelReach(const Fall &fall)
    {
        return std::min(LevelReach, (fall.top() - fall.foot()) * 0.4f); // never both of its ends
    }

    // How long a triangle's side may be at a place in a pool, or on this fall: short near a crease
    // that will be rounded.
    float longestSide(const Point &place, const Fall *on) const
    {
        const auto longest = [](const Fall &fall, float distance) {
            return SmallestSide * fall.scale()
                    + Coarsening * std::max(distance - Bend * fall.scale(), 0.0f);
        };
        if (on)
            return longest(*on, on->distanceToCrease(place));
        float least = std::numeric_limits<float>::infinity();
        for (const Fall &fall : m_falls) {
            if (isAtTop(fall, place[1]))
                least = std::min(least, longest(fall, fall.distanceToTop(place)));
            if (isAtFoot(fall, place[1]))
                least = std::min(least, longest(fall, fall.distanceToFoot(place)));
        }
        return least;
    }

    // It only looks at the side itself, so both triangles that share one split it alike.
    bool isTooLong(const Point &a, const Point &b, const Fall *on) const
    {
        // Water falls down high cliffs, where only its shape across the map matters.
        const float length = std::hypot(b[0] - a[0], m_ground ? 0 : b[1] - a[1], b[2] - a[2]);
        if (on && m_ground && length > SmallestSide) // so that it can follow the ground
            return true;
        for (const float part : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
            if (length > longestSide({std::lerp(a[0], b[0], part), std::lerp(a[1], b[1], part),
                                      std::lerp(a[2], b[2], part)}, on))
                return true;
        }
        return false;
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

    // The ground below a place, or halfway to the next corners if that is higher: the ground's folds
    // would stick out between them.
    float bedAt(const Point &place) const
    {
        constexpr float Halfway = SmallestSide / 2;
        float highest = groundHeightAt(*m_ground, place[0], place[2]);
        for (const auto &[east, north] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) {
            // On a cliff that would lift it off the rock, so only as far as the film is deep.
            const float there = groundHeightAt(*m_ground, place[0] + float(east) * Halfway,
                                               place[2] + float(north) * Halfway);
            highest = std::max(highest, std::min(there, highest + Film));
        }
        return highest;
    }

    // How high the water is on the lip, straight above or below a place: worn down, but not into its
    // bed.
    float lipHeight(const Point &place, const Fall &fall) const
    {
        const Point lip = fall.lipAt(fall.onto(place).second);
        const auto [along, across] = fall.onto(lip);
        const float bent = 1 - smooth(fall.beside(along, across) / (Beside * fall.scale()));
        const float worn = std::lerp(fall.top(), fall.rounded(along), bent);
        if (!m_ground)
            return worn;
        const float up = std::hypot(steepnessAt(fall, along), 1.0f);
        const float bed = bedAt(lip);
        return std::max(worn, std::min(bed + Film * up, fall.top()));
    }

    // Where the ground would hide a fall that lies just below it, the water runs over it as a film,
    // which gets thinner the deeper the fall lies.
    float aboveGround(const Point &place, float height, const Fall &fall) const
    {
        if (!m_ground)
            return height;
        const float along = fall.onto(place).first;
        const float toFoot = -fall.beyond(along);
        const float end = std::min(FilmEnd * fall.scale(), (toFoot - fall.before(along)) * 0.15f);
        const float ground = bedAt(place);
        // On a cliff, a little way out from it is a long way up.
        const float up = std::hypot(steepnessAt(fall, along), 1.0f);
        // Metres into the rock. Just below the lip that doesn't count: the pool runs over all that
        // is lower than itself, and only gathers in the channel from there.
        const float gathered = smooth(-fall.before(along) / (Gathering * fall.scale()));
        const float buried = std::max(ground - height, 0.0f) / up * gathered;
        // It can't get higher than where it comes from.
        const float highest = fall.before(along) < 0 ? lipHeight(place, fall) : fall.top();
        const float film = std::min(ground + (Film - FilmSlope * buried) * up, highest);
        const float share = smooth(toFoot / end) * (1 - smooth(buried * FilmSlope / Film - 1));
        return std::lerp(height, std::max(height, film), share);
    }

    LiquidCorner onFall(const Point &place, const Fall &fall) const
    {
        const auto [along, across] = fall.onto(place);
        const float bent = 1 - smooth(fall.beside(along, across) / (Beside * fall.scale()));
        LiquidCorner corner;
        const float height = place[1] + (fall.rounded(along) - fall.height(along)) * bent;
        corner.place = {place[0], aboveGround(place, height, fall), place[2]};
        corner.normal = normalOf(fall.way(), steepnessAt(fall, along));
        corner.way = fall.way();
        corner.fall = fall.share(place);
        corner.splash = fall.splash(place);
        corner.isMoved = true;
        return corner;
    }

    // How far a pool is filled up near the foot of a fall, also under it.
    static float bulge(const Fall &fall, float along)
    {
        const float beyond = fall.beyond(along);
        if (beyond < 0)
            return fall.lift() * (1 - smooth((-beyond / fall.scale() - 1) / Bend));
        return fall.rounded(along) - fall.foot();
    }

    // Goes on into a pool from a row of the stream, on the pool's own shape. Their corners don't lie
    // at the same places, so without that there would be slits between them.
    void addOverlap(const Fall &fall, const FallStream &stream, std::size_t row, float direction,
                    std::span<const WaterTriangle> water)
    {
        constexpr int Steps = 3;
        const float level = direction < 0 ? fall.top() : fall.foot();
        const auto corner = [&](int step, std::size_t column) {
            const auto [x, z] = stream.placeOf(row, column);
            const float along = direction * float(step) * stream.step;
            return inPool({x + fall.way()[0] * along, level, z + fall.way()[1] * along});
        };
        const auto isPool = [&](const LiquidCorner &there) {
            const auto still = stillLevelAt(water, there.place[0], there.place[2]);
            return still && std::abs(*still - level) < levelReach(fall);
        };
        for (std::size_t column = 0; column + 1 < stream.columns; ++column) {
            const std::size_t left = stream.index(row, column);
            if (!stream.wet[left] && !stream.wet[left + 1])
                continue;
            if (std::isnan(stream.heights[left]) || std::isnan(stream.heights[left + 1]))
                continue;
            for (int step = 0; step < Steps; ++step) {
                const std::array<LiquidCorner, 4> cell{corner(step, column), corner(step, column + 1),
                                                       corner(step + 1, column),
                                                       corner(step + 1, column + 1)};
                if (!isPool(cell[2]) || !isPool(cell[3]))
                    break;
                for (const std::size_t i : {0, 1, 2, 2, 1, 3})
                    m_corners.push_back(cell[i]);
            }
        }
    }

    void addStream(const Fall &fall, const FallStream &stream, std::span<const WaterTriangle> water)
    {
        addOverlap(fall, stream, 0, -1, water);
        addOverlap(fall, stream, stream.rows - 1, 1, water);
        const auto corner = [&](std::size_t row, std::size_t column) {
            const auto [x, z] = stream.placeOf(row, column);
            const Point place{x, stream.heights[stream.index(row, column)], z};
            if (row == 0)
                return inPool({x, fall.top(), z});
            const auto [along, across] = fall.onto(place);
            LiquidCorner corner;
            corner.place = place;
            // It joins the pools at both ends, however those bend there.
            const float own = smooth(-fall.before(along) / (Bend * fall.scale()));
            corner.place[1] = std::lerp(lipHeight(place, fall), place[1], own);
            const float bent = 1 - smooth(fall.beside(along, across) / (Beside * fall.scale()));
            corner.place[1] = std::max(corner.place[1], fall.foot() + bulge(fall, along) * bent);
            const auto slope = [&](std::size_t next, std::size_t last, float steps) {
                const float drop = stream.heights[last] - stream.heights[next];
                return std::isnan(drop) || steps == 0 ? 0.0f : drop / (steps * stream.step);
            };
            const std::size_t up = row > 0 ? row - 1 : row;
            const std::size_t down = std::min(row + 1, stream.rows - 1);
            const std::size_t left = column > 0 ? column - 1 : column;
            const std::size_t right = std::min(column + 1, stream.columns - 1);
            const float ahead = slope(stream.index(down, column), stream.index(up, column),
                                      float(down - up));
            const float aside = slope(stream.index(row, right), stream.index(row, left),
                                      float(right - left));
            const float length = std::hypot(ahead, aside, 1.0f);
            const Way &way = fall.way();
            const Point pool = normalOf(way, steepnessAt(fall, along) * bent);
            const float ownNormal = own * smooth(-fall.beyond(along) / (Bend * fall.scale()));
            corner.normal = {std::lerp(pool[0], (way[0] * ahead - way[1] * aside) / length, ownNormal),
                             std::lerp(pool[1], 1 / length, ownNormal),
                             std::lerp(pool[2], (way[1] * ahead + way[0] * aside) / length, ownNormal)};
            const float size = std::hypot(corner.normal[0], corner.normal[1], corner.normal[2]);
            for (float &axis : corner.normal)
                axis /= size;
            corner.way = way;
            corner.fall = fall.share(place);
            corner.splash = fall.splash(place);
            corner.isMoved = true;
            return corner;
        };
        for (std::size_t row = 0; row + 1 < stream.rows; ++row) {
            for (std::size_t column = 0; column + 1 < stream.columns; ++column) {
                bool isWet = false;
                bool isWhole = true;
                for (const auto &[r, c] : {std::pair{row, column}, {row, column + 1},
                                           {row + 1, column}, {row + 1, column + 1}}) {
                    isWet |= stream.wet[stream.index(r, c)] != 0;
                    isWhole &= !std::isnan(stream.heights[stream.index(r, c)]);
                }
                if (!isWet || !isWhole)
                    continue;
                for (const auto &[r, c] : {std::pair{row, column}, {row, column + 1},
                                           {row + 1, column}, {row + 1, column},
                                           {row, column + 1}, {row + 1, column + 1}})
                    m_corners.push_back(corner(r, c));
            }
        }
    }

    LiquidCorner inPool(const Point &place) const
    {
        LiquidCorner corner;
        corner.place = place;
        for (const Fall &fall : m_falls) {
            const auto [along, across] = fall.onto(place);
            const bool atTop = isAtTop(fall, place[1]) && fall.before(along) > -Overhang;
            const bool atFoot = isAtFoot(fall, place[1]);
            if ((!atTop && !atFoot) || fall.distance(place) >= Join * fall.scale() * 1.5f)
                continue;
            if (atFoot)
                corner.splash = std::max(corner.splash, fall.splash(place));
            const float share = fall.share(place);
            if (share < corner.fall)
                continue;
            corner.fall = share;
            corner.way = fall.way(); // a little farther than its look, or it would fade to nothing
            const float bent = 1 - smooth(fall.beside(along, across) / (Beside * fall.scale()));
            float height = place[1];
            if (atTop) // it hangs over the fall no longer
                height = std::min(height, height + fall.height(along) - fall.top());
            if (atFoot)
                height += bulge(fall, along);
            else
                height += fall.rounded(along) - fall.height(along);
            corner.place[1] = std::lerp(place[1], height, bent);
            if (atTop && m_ground) {
                // It bends down as far as the water on the lip, which may be held up by its bed.
                const float worn = fall.top() - fall.rounded(fall.onto(fall.lipAt(across)).first);
                const float down = fall.top() - lipHeight(place, fall);
                if (fall.before(along) >= 0 && worn * bent > 0.01f)
                    corner.place[1] = std::lerp(place[1], corner.place[1],
                                                std::min(down / (worn * bent), 1.0f));
                corner.place[1] = aboveGround(place, corner.place[1], fall);
                // What reaches out over the lip lies below the water that runs down there.
                if (fall.stream() && fall.before(along) < 0) {
                    const auto stream = fall.stream()->heightAt(along, across);
                    corner.place[1] = std::min(corner.place[1], stream.value_or(place[1]) - 0.3f);
                }
            }
            corner.normal = normalOf(fall.way(), steepnessAt(fall, along) * bent);
        }
        corner.isMoved = std::abs(corner.place[1] - place[1]) > 0.01f;
        return corner;
    }

    const PlayfieldGround *const m_ground; // may be null
    std::vector<Fall> m_falls;
    std::vector<LiquidCorner> m_corners;
};

} // namespace

std::vector<LiquidCorner> buildLiquidShape(std::span<const WaterTriangle> water,
                                           std::uint32_t still, const PlayfieldGround *ground)
{
    return SurfaceBuilder(water, still, ground).take();
}

std::vector<WaterTriangle> markSteepWater(std::span<const WaterTriangle> water)
{
    std::vector<WaterTriangle> marked(water.begin(), water.end());
    for (WaterTriangle &triangle : marked) {
        if ((triangle.type & 1) || triangle.type == StillLiquid::Lava)
            continue;
        const Point normal = upwardNormal(triangle);
        if (std::hypot(normal[0], normal[2]) > Steep * normal[1])
            ++triangle.type;
    }
    return marked;
}

std::vector<FallFoot> findFallFeet(std::span<const WaterTriangle> water, std::uint32_t still,
                                   const PlayfieldGround *ground)
{
    std::vector<WaterTriangle> pools;
    std::ranges::copy_if(water, std::back_inserter(pools), [still](const WaterTriangle &triangle) {
        return triangle.type == still;
    });
    std::vector<FallFoot> feet;
    const auto falls = fallsOf(water, still, fallNumbers(water, ground), ground);
    for (const auto &[number, fall] : falls) {
        const std::array<Point, 2> foot = fall.footLine();
        const Point beyond = beyondFoot(fall);
        const std::optional<float> level = stillLevelAt(pools, beyond[0], beyond[2]);
        if (level && std::abs(*level - fall.foot()) < LevelReach)
            feet.push_back({foot[0], foot[1], fall.way(), fall.top() - fall.foot(), *level});
    }
    return feet;
}

std::vector<FallGuide> findFallGuides(std::span<const WaterTriangle> water, std::uint32_t still,
                                      const PlayfieldGround *ground)
{
    std::vector<WaterTriangle> pools;
    std::ranges::copy_if(water, std::back_inserter(pools), [still](const WaterTriangle &triangle) {
        return triangle.type == still;
    });
    std::vector<FallGuide> guides;
    for (const auto &[number, fall] : fallsOf(water, still, fallNumbers(water, ground), ground)) {
        FallGuide &guide = guides.emplace_back(fall.guide());
        const Point beyond = beyondFoot(fall);
        const std::optional<float> level = stillLevelAt(pools, beyond[0], beyond[2]);
        if (level && std::abs(*level - fall.foot()) < LevelReach)
            guide.poolLevel = *level;
    }
    return guides;
}

} // namespace neweden

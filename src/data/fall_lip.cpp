// SPDX-License-Identifier: GPL-3.0-only
#include "fall_lip.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace neweden {

namespace {

constexpr float Step = LipFlow::Width; // metres between two places looked at
constexpr float Before = 6; // metres before the game's lip that the edge is looked for from
constexpr float Beside = 8; // metres to each side of the game's fall that the water may reach
constexpr float Over = 2; // metres along, over which the ground at the edge drops
constexpr float Drop = 1.5f; // by at least this much
constexpr float WholeBefore = 1.5f; // cells before the edge that the river still has its whole depth
constexpr float Film = 1; // metres of water, under which it's only the river's edge on its bank
constexpr float Shallowest = 0.1f; // metres of water that count
constexpr float Slowest = 0.5f; // metres a second that the water leaves the lip at, for its curve
// Metres before and past its foot that a fall comes down on. It lands mostly past it, thrown out as
// it is, so that the water isn't pressed up against the cliff.
constexpr float LandsBefore = 1, LandsPast = 11;
constexpr float MostRise = 0.1f; // metres that a fall raises a lake with no way out by
// Metres a second that a fall strikes such a lake with at most: what stands above a cliff can seem to
// be a hundred times what a river brings.
constexpr float MostStriking = 0.5f;
constexpr float Gathers = 3; // times the water that its foam counts by there, as no river takes it away
constexpr float WidestLip = 40; // metres to each side that still water is followed over low ground
constexpr float LipSpeed = 2; // metres a second, of water that comes from no simulated river
constexpr float LeastDepth = 0.3f; // metres of it on the lip
constexpr float Sill = 8; // metres before the lip that the ground can hold it back from

// The river's water at a place on the lip, between the middles of the cells around it. What runs
// through there is as much as runs through the cells, so that the lip carries all of the river.
LipFlow flowAt(const FallGuide &fall, const RiverGrid &grid,
               std::span<const ShallowWater::Cell> water, float along, float across)
{
    const float x = fall.way[0] * along - fall.way[1] * across;
    const float z = fall.way[1] * along + fall.way[0] * across;
    const float column = (x - grid.x) / grid.cellSize - 0.5f;
    const float row = (z - grid.z) / grid.cellSize - 0.5f;
    const float left = std::floor(column), low = std::floor(row);
    LipFlow flow{.across = across};
    float wet = 0;
    std::array<float, 2> carried{}; // depth times speed, on the grid's columns and rows
    for (const float r : {low, low + 1}) {
        for (const float c : {left, left + 1}) {
            if (c < 0 || r < 0 || c >= float(grid.columns) || r >= float(grid.rows))
                continue;
            const std::size_t cell = grid.index(std::uint32_t(c), std::uint32_t(r));
            if (ShallowWater::isDry(water[cell].depth))
                continue;
            const float part = (1 - std::abs(column - c)) * (1 - std::abs(row - r));
            wet += part;
            flow.level += part * (grid.ground[cell] + water[cell].depth);
            flow.depth += part * water[cell].depth;
            for (std::size_t axis = 0; axis < 2; ++axis)
                carried[axis] += part * water[cell].depth * water[cell].speed[axis];
        }
    }
    if (ShallowWater::isDry(flow.depth))
        return {.across = across};
    flow.level /= wet;
    flow.along = std::max((fall.way[0] * carried[0] + fall.way[1] * carried[1]) / flow.depth, 0.0f);
    flow.aside = (fall.way[0] * carried[1] - fall.way[1] * carried[0]) / flow.depth;
    return flow;
}

// How high the river's bed is at a place on the lip, and the rock beside it, between the middles of
// the cells around it.
float bedAt(const FallGuide &fall, const RiverGrid &grid, float along, float across)
{
    const float x = fall.way[0] * along - fall.way[1] * across;
    const float z = fall.way[1] * along + fall.way[0] * across;
    const float column = std::clamp((x - grid.x) / grid.cellSize - 0.5f, 0.0f, float(grid.columns - 1));
    const float row = std::clamp((z - grid.z) / grid.cellSize - 0.5f, 0.0f, float(grid.rows - 1));
    const auto left = std::uint32_t(column), low = std::uint32_t(row);
    const std::uint32_t right = std::min(left + 1, grid.columns - 1);
    const std::uint32_t high = std::min(low + 1, grid.rows - 1);
    const auto groundAt = [&grid](std::uint32_t c, std::uint32_t r) {
        return grid.ground[grid.index(c, r)];
    };
    const float part = column - float(left);
    return std::lerp(std::lerp(groundAt(left, low), groundAt(right, low), part),
                     std::lerp(groundAt(left, high), groundAt(right, high), part), row - float(low));
}

// Leaves out what has already run down the rock on either side, well below the river: the fall's
// surface would jump down to it. The rest carries its water, so that none of the river's is lost.
void dropFallen(std::vector<LipFlow> &flow)
{
    std::vector<float> levels;
    for (const LipFlow &strip : flow) {
        if (strip.depth > 0)
            levels.push_back(strip.level);
    }
    if (levels.empty())
        return;
    // The middle one of them all: what has fallen would pull an average down.
    const auto middle = levels.begin() + std::ptrdiff_t(levels.size() / 2);
    std::ranges::nth_element(levels, middle);
    const auto isUp = [level = *middle](const LipFlow &strip) {
        return strip.depth > 0 && strip.level > level - Drop;
    };
    const auto isFallen = [&isUp](const LipFlow &strip) { return strip.depth > 0 && !isUp(strip); };
    const auto first = std::ranges::find_if(flow, isUp);
    const auto last = std::find_if(flow.rbegin(), flow.rend(), isUp).base();
    if (std::distance(first, last) <= 1)
        return;
    const double before = dischargeOf(flow);
    if (std::any_of(last, flow.end(), isFallen))
        flow.erase(last, flow.end());
    if (std::any_of(flow.begin(), first, isFallen))
        flow.erase(flow.begin(), first);
    if (const double left = dischargeOf(flow); left > 0) {
        for (LipFlow &strip : flow)
            strip.along *= float(before / left);
    }
}

// A film on the banks lies higher up than the river beside it. Over the lip it goes no higher than
// that, or the fall's surface would climb the rock on either side.
void lowerFilms(std::vector<LipFlow> &flow)
{
    const std::vector<LipFlow> before = flow;
    for (LipFlow &strip : flow) {
        if (!(strip.depth > 0) || strip.depth >= Film)
            continue;
        const LipFlow *nearest = nullptr;
        for (const LipFlow &other : before) {
            if (other.depth >= Film
                && (!nearest || std::abs(other.across - strip.across)
                                    < std::abs(nearest->across - strip.across)))
                nearest = &other;
        }
        if (nearest)
            strip.level = std::min(strip.level, nearest->level);
    }
}

} // namespace

double dischargeOf(std::span<const LipFlow> flow)
{
    double sum = 0;
    for (const LipFlow &strip : flow)
        sum += double(strip.depth) * strip.along * LipFlow::Width;
    return sum;
}

float speedOf(std::span<const LipFlow> flow)
{
    double carried = 0;
    for (const LipFlow &strip : flow)
        carried += double(strip.depth) * strip.along * LipFlow::Width * strip.along;
    const double discharge = dischargeOf(flow);
    return discharge > 0 ? float(carried / discharge) : 0;
}

std::optional<FallLip> findFallLip(const FallGuide &fall, const RiverGrid &grid,
                                   std::span<const ShallowWater::Cell> water)
{
    if (fall.profile.size() < 2 || fall.widths.empty())
        return std::nullopt;
    const auto cellAt = [&](float along, float across) -> std::optional<std::size_t> {
        const float x = fall.way[0] * along - fall.way[1] * across;
        const float z = fall.way[1] * along + fall.way[0] * across;
        const float column = std::floor((x - grid.x) / grid.cellSize);
        const float row = std::floor((z - grid.z) / grid.cellSize);
        if (column < 0 || row < 0 || column >= float(grid.columns) || row >= float(grid.rows))
            return std::nullopt;
        return grid.index(std::uint32_t(column), std::uint32_t(row));
    };
    // The river's water is well above the pool's.
    const float middle = (fall.profile.front()[1] + fall.profile.back()[1]) / 2;
    const auto isRiver = [&](std::size_t cell) {
        return water[cell].depth > Shallowest && grid.ground[cell] + water[cell].depth > middle;
    };
    const float from = fall.widths.front().left - Beside, to = fall.widths.front().right + Beside;
    for (float along = fall.profile.front()[0] - Before; along < fall.profile.back()[0]; along += Step) {
        float drop = 0, level = 0, left = to, right = from;
        int count = 0;
        for (float across = from; across <= to; across += Step) {
            const auto here = cellAt(along, across), beyond = cellAt(along + Over, across);
            if (!here || !beyond || !isRiver(*here))
                continue;
            drop += grid.ground[*here] - grid.ground[*beyond];
            level += grid.ground[*here] + water[*here].depth;
            left = std::min(left, across);
            right = std::max(right, across);
            ++count;
        }
        if (count > 0 && right > left && drop / float(count) >= Drop) {
            FallLip lip{{}, along, left, right, level / float(count)};
            const int strips = int(std::lround((right - left) / Step));
            for (int i = 0; i <= strips; ++i) {
                // The drop beyond pulls the last cell before it down to a fraction of its depth. All
                // of the river's volume goes over, so it's taken from before that cell.
                const float across = left + float(i) * Step;
                LipFlow flow = flowAt(fall, grid, water, along - WholeBefore * grid.cellSize, across);
                if (!(flow.depth > 0))
                    flow = flowAt(fall, grid, water, along, across);
                lip.flow.push_back(flow);
            }
            dropFallen(lip.flow);
            lip.left = lip.flow.front().across;
            lip.right = lip.flow.back().across;
            // As wide as the river is, without the films that cling to the rock on either side, and
            // without what stands in the lee of a rock: the river doesn't come through that.
            const auto isDeep = [&](const LipFlow &strip) {
                return strip.depth >= Film
                        && bedAt(fall, grid, along - WholeBefore * grid.cellSize, strip.across)
                        < strip.level;
            };
            const auto first = std::ranges::find_if(lip.flow, isDeep);
            const auto last = std::find_if(lip.flow.rbegin(), lip.flow.rend(), isDeep).base();
            if (std::distance(first, last) > 1) {
                lip.flow.erase(last, lip.flow.end());
                lip.flow.erase(lip.flow.begin(), first);
                lip.left = lip.flow.front().across;
                lip.right = lip.flow.back().across;
            }
            lowerFilms(lip.flow);
            float whole = 0;
            int wet = 0;
            for (const LipFlow &strip : lip.flow) {
                if (strip.depth > 0) {
                    whole += strip.level;
                    ++wet;
                }
            }
            if (wet > 0)
                lip.level = whole / float(wet);
            return lip;
        }
    }
    return std::nullopt;
}

FallGuide fallFrom(const FallGuide &fall, const FallLip &lip)
{
    FallGuide from = fall;
    const float bottom = fall.profile.back()[1];
    const float pushed = std::max(speedOf(lip.flow), Slowest);
    from.profile.assign(1, {lip.along, lip.level});
    for (float out = 1;; out += 1) {
        const float height = lip.level - 9.81f / 2 * (out / pushed) * (out / pushed);
        if (height <= bottom) {
            const float reach = pushed * std::sqrt(std::max(lip.level - bottom, 0.0f) * 2 / 9.81f);
            from.profile.push_back({lip.along + std::max(reach, 0.1f), bottom});
            break;
        }
        from.profile.push_back({lip.along + out, height});
    }
    // It lands no nearer to the cliff than the game's does.
    from.profile.back()[0] = std::max(from.profile.back()[0], fall.profile.back()[0]);
    std::erase_if(from.widths, [&lip](const FallGuide::Width &width) { return width.along <= lip.along; });
    from.widths.insert(from.widths.begin(), {lip.along, lip.left, lip.right});
    return from;
}

FallGuide widenedLip(const FallGuide &fall, const PlayfieldGround &ground)
{
    FallGuide wide = fall;
    const float lip = fall.profile.front()[0];
    const float level = fall.profile.front()[1];
    const auto wetTo = [&](float from, float direction) {
        float across = from;
        while (std::abs(across - from) < WidestLip) {
            const float next = across + direction * Step;
            const float x = fall.way[0] * lip - fall.way[1] * next;
            const float z = fall.way[1] * lip + fall.way[0] * next;
            if (groundHeightAt(ground, x, z) >= level)
                break;
            across = next;
        }
        return across;
    };
    wide.widths.front().left = wetTo(fall.widths.front().left, -1);
    wide.widths.front().right = wetTo(fall.widths.front().right, 1);
    return wide;
}

std::vector<LipFlow> standingFlow(const FallGuide &fall, const PlayfieldGround &ground)
{
    std::vector<LipFlow> flow;
    const float lip = fall.profile.front()[0];
    const float level = fall.profile.front()[1];
    const FallGuide::Width &wide = fall.widths.front();
    const int strips = int(std::max(wide.right - wide.left, 0.0f) / LipFlow::Width);
    for (int i = 0; i <= strips; ++i) {
        const float across = wide.left + float(i) * LipFlow::Width;
        const auto depthAt = [&](float along) {
            const float x = fall.way[0] * along - fall.way[1] * across;
            const float z = fall.way[1] * along + fall.way[0] * across;
            return level - groundHeightAt(ground, x, z);
        };
        // At the lip the ground can have dropped away already. No more comes over than the shallowest
        // place before it lets through, back to the shore if that's near.
        float depth = std::max(depthAt(lip), LeastDepth);
        for (float before = Step; before <= Sill; before += Step) {
            const float here = depthAt(lip - before);
            if (here < LeastDepth)
                break;
            depth = std::min(depth, here);
        }
        flow.push_back({across, level, depth, LipSpeed, 0});
    }
    return flow;
}

namespace {

// The ground as a fall's water meets it: along, height and across.
class Rock
{
public:
    using Place = std::array<float, 3>;

    Rock(const PlayfieldGround &ground, std::array<float, 2> way) : m_ground(ground), m_way(way) {}

    float heightAt(float along, float across) const
    {
        return groundHeightAt(m_ground, m_way[0] * along - m_way[1] * across,
                              m_way[1] * along + m_way[0] * across);
    }

    // Which way it faces there.
    Place facingAt(const Place &place) const
    {
        constexpr float Around = 0.25f; // metres to each side that its slope is taken over
        const float ahead = (heightAt(place[0] + Around, place[2]) - heightAt(place[0] - Around, place[2]))
                / (2 * Around);
        const float aside = (heightAt(place[0], place[2] + Around) - heightAt(place[0], place[2] - Around))
                / (2 * Around);
        const float length = std::sqrt(1 + ahead * ahead + aside * aside);
        return {-ahead / length, 1 / length, -aside / length};
    }

    // The same, seen from beside the fall: only out from it and up.
    std::array<float, 2> outAt(const Place &place) const
    {
        const Place facing = facingAt(place);
        const float length = std::hypot(facing[0], facing[1]);
        return {facing[0] / length, facing[1] / length};
    }

    // Whether that is a steep bank beside the water, and not what the water falls down.
    bool isBankAt(const Place &place) const
    {
        constexpr float Steep = 0.7f; // of how much it faces up, under this
        const Place facing = facingAt(place);
        return facing[1] < Steep && std::abs(facing[2]) > std::abs(facing[0]);
    }

    // Moves a place in the rock, or nearer to it than that, out of it. Returns whether it was.
    bool pushOut(Place &place, float least) const
    {
        constexpr int Tries = 4; // a corner can push it into the next face
        bool wasIn = false;
        for (int i = 0; i < Tries; ++i) {
            const std::array<float, 2> out = outAt(place);
            const float in = least - (place[1] - heightAt(place[0], place[2])) * out[1];
            if (in <= 0)
                break;
            wasIn = true;
            place[0] += out[0] * in;
            place[1] += out[1] * in;
        }
        return wasIn;
    }

    // Metres to the rock behind a place or below it, whichever is less.
    float clearOf(const Place &place) const
    {
        constexpr float Farthest = 8, Step = 0.25f;
        const float above = std::max(place[1] - heightAt(place[0], place[2]), 0.0f);
        float back = 0;
        while (back < std::min(above, Farthest) && heightAt(place[0] - back, place[2]) < place[1])
            back += Step;
        return std::min(above, back);
    }

private:
    const PlayfieldGround &m_ground;
    std::array<float, 2> m_way;
};

constexpr float FilmOut = 0.15f; // metres out from the rock that water which slides on it lies
constexpr float Rubs = 0.166f; // of its speed, for each metre that it slides at a metre a second

FallPath pathFrom(const Rock &rock, float lip, const LipFlow &start, float bottom, float farthest)
{
    constexpr float Seconds = 1.0f / 240, Longest = 20;
    constexpr float AtRest = 0.3f; // metres a second
    FallPath path;
    Rock::Place at{lip, start.level, start.across};
    std::array<float, 2> speed{std::max(start.along, Slowest), 0};
    path.points.push_back({at});
    float since = 0; // metres from the last point
    constexpr float Climbs = 0.4f; // metres at the most
    float lowest = start.level;
    bool isInBank = false;
    for (float time = 0; time < Longest && at[1] > bottom && at[0] < farthest; time += Seconds) {
        const Rock::Place before = at;
        speed[1] -= 9.81f * Seconds;
        at[0] += speed[0] * Seconds;
        at[1] += speed[1] * Seconds;
        const bool isIn = at[1] < rock.heightAt(at[0], at[2]);
        isInBank = isIn && (isInBank || rock.isBankAt(at));
        if (!isInBank && rock.pushOut(at, FilmOut)) {
            // Only what runs along the rock is left of its speed, and the rock slows that.
            const std::array<float, 2> out = rock.outAt(at);
            const float into = std::min(speed[0] * out[0] + speed[1] * out[1], 0.0f);
            speed = {speed[0] - into * out[0], speed[1] - into * out[1]};
            const float fast = std::hypot(speed[0], speed[1]);
            for (float &part : speed)
                part *= std::max(1 - Rubs * fast * Seconds, 0.0f);
            // Nor does it climb over what it lands against.
            lowest = std::min(lowest, at[1]);
            if ((time > 1 && fast < AtRest) || at[1] > lowest + Climbs)
                break;
        }
        const float moved = std::hypot(at[0] - before[0], at[1] - before[1]);
        for (float to = FallPath::Spacing - since; to <= moved; to += FallPath::Spacing) {
            const float part = to / moved;
            path.points.push_back({.place = {std::lerp(before[0], at[0], part),
                                             std::lerp(before[1], at[1], part), at[2]},
                                   .isInBank = isInBank});
        }
        since = std::fmod(since + moved, FallPath::Spacing);
    }
    return path;
}

// Moves all that runs in the open out of the rock.
void settle(const Rock &rock, std::vector<FallPath> &paths)
{
    for (FallPath &path : paths) {
        for (FallPath::Point &point : path.points) {
            if (point.runs && !point.isInBank)
                rock.pushOut(point.place, FilmOut);
        }
    }
}

} // namespace

std::vector<FallPath> fallPaths(const PlayfieldGround &ground, std::array<float, 2> way, float lip,
                                std::span<const LipFlow> starts, float bottom, float farthest)
{
    constexpr int Passes = 40; // times they are evened out across
    constexpr int PushedEach = 8; // passes
    const Rock rock(ground, way);
    std::vector<FallPath> paths;
    std::size_t most = 0;
    for (const LipFlow &start : starts) {
        paths.push_back(pathFrom(rock, lip, start, bottom, farthest));
        most = std::max(most, paths.back().points.size());
    }
    for (FallPath &path : paths) {
        while (path.points.size() < most) {
            FallPath::Point next = path.points.back();
            next.place[1] -= FallPath::Spacing;
            next.runs = false;
            path.points.push_back(next);
        }
    }
    for (int pass = 0; pass < Passes; ++pass) {
        // It settles over the rock, instead of being pushed into folds by it at the end.
        if (pass % PushedEach == 0)
            settle(rock, paths);
        const std::vector<FallPath> before = paths;
        for (std::size_t p = 1; p + 1 < paths.size(); ++p) {
            // They don't start equally far apart, and keep the distances that they start at.
            const float left = starts[p - 1].across, right = starts[p + 1].across;
            const float part = right > left ? (starts[p].across - left) / (right - left) : 0.5f;
            for (std::size_t i = 0; i < most; ++i) {
                for (std::size_t axis = 0; axis < 2; ++axis)
                    paths[p].points[i].place[axis] = 0.5f * before[p].points[i].place[axis]
                            + 0.5f * std::lerp(before[p - 1].points[i].place[axis],
                                               before[p + 1].points[i].place[axis], part);
            }
        }
    }
    settle(rock, paths);
    for (FallPath &path : paths) {
        for (FallPath::Point &point : path.points) {
            if (!point.runs)
                continue;
            point.clear = rock.clearOf(point.place);
            // Straight into the rock that it slides on, and back to the cliff from where it falls free.
            constexpr float Free = 1.4f; // metres
            const float free = std::min(point.clear / Free, 1.0f);
            const Rock::Place facing = rock.facingAt(point.place);
            Rock::Place &to = point.toRock;
            for (std::size_t axis = 0; axis < 3; ++axis)
                to[axis] = std::lerp(-facing[axis], axis == 0 ? -1.0f : 0.0f, free);
            const float length = std::max(std::hypot(to[0], to[1], to[2]), 0.01f);
            for (float &part : to)
                part /= length;
        }
    }
    return paths;
}

namespace {

// The height that a fall's river is above, and the water it lands in below.
float middleOf(const FallGuide &fall)
{
    return (fall.profile.front()[1] + fall.profile.back()[1]) / 2;
}

} // namespace

bool landsAt(const FallGuide &fall, float x, float z, float level)
{
    if (fall.profile.empty() || fall.widths.empty())
        return false;
    const float foot = fall.profile.back()[0];
    const FallGuide::Width &wide = fall.widths.back();
    const float along = fall.way[0] * x + fall.way[1] * z;
    const float across = -fall.way[1] * x + fall.way[0] * z;
    return level < middleOf(fall) && along >= foot - LandsBefore && along <= foot + LandsPast
            && across >= wide.left && across <= wide.right;
}

namespace {

// The cells of the grid's own water that the fall comes down on. Where rivers run in terraces there
// can be another one beside its foot that stands higher.
std::vector<std::size_t> landingOf(const RiverGrid &grid, const FallGuide &fall)
{
    std::vector<std::size_t> cells;
    for (std::uint32_t row = 0; row < grid.rows; ++row) {
        for (std::uint32_t column = 0; column < grid.columns; ++column) {
            const float x = grid.x + (float(column) + 0.5f) * grid.cellSize;
            const float z = grid.z + (float(row) + 0.5f) * grid.cellSize;
            const std::size_t cell = grid.index(column, row);
            if (landsAt(fall, x, z, grid.refilled[cell])) // not if it's no number
                cells.push_back(cell);
        }
    }
    return cells;
}

} // namespace

std::optional<PoolLevel> poolUnder(const RiverGrid &grid, const FallGuide &fall)
{
    std::optional<PoolLevel> pool;
    double sum = 0;
    int count = 0;
    for (const std::size_t cell : landingOf(grid, fall)) {
        const float level = grid.levels[cell];
        if (!(level - grid.ground[cell] > Shallowest) || level >= middleOf(fall))
            continue; // nor if it's no number
        if (!pool)
            pool = PoolLevel{level, level};
        pool->highest = std::max(pool->highest, level);
        sum += level;
        ++count;
    }
    if (pool)
        pool->average = float(sum / count);
    return pool;
}

bool pourFall(RiverGrid &grid, const FallGuide &fall, double discharge)
{
    const std::vector<std::size_t> cells = landingOf(grid, fall);
    const double area = double(cells.size()) * grid.cellSize * grid.cellSize;
    double striking = discharge;
    if (grid.isClosed) {
        striking = std::min(discharge * Gathers, MostStriking * area);
        const auto own = std::ranges::count_if(grid.refilled, [](float level) { return !std::isnan(level); });
        const double lost = double(own) * grid.cellSize * grid.cellSize * MostRise
                * ShallowWater::Settings().refill;
        discharge = std::min(discharge, lost);
    } else if (!cells.empty()) {
        // All of it runs on to where the body's water leaves: refilling must not take it away again.
        for (std::size_t cell = 0; cell < grid.refilled.size(); ++cell) {
            if (!std::isnan(grid.refilled[cell]))
                grid.runs[cell] = 1;
        }
        leadToOutlets(grid, cells, discharge);
    }
    for (const std::size_t cell : cells) {
        grid.poured[cell] += float(discharge / area);
        grid.striking[cell] += float(striking / area);
    }
    return !cells.empty();
}

} // namespace neweden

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

namespace {

// The height that a fall's river is above, and the water it lands in below.
float middleOf(const FallGuide &fall)
{
    return (fall.profile.front()[1] + fall.profile.back()[1]) / 2;
}

// The cells of the grid's own water that the fall comes down on. Where rivers run in terraces there
// can be another one beside its foot that stands higher.
std::vector<std::size_t> landingOf(const RiverGrid &grid, const FallGuide &fall)
{
    std::vector<std::size_t> cells;
    if (fall.profile.empty() || fall.widths.empty())
        return cells;
    const float foot = fall.profile.back()[0];
    const FallGuide::Width &wide = fall.widths.back();
    for (std::uint32_t row = 0; row < grid.rows; ++row) {
        for (std::uint32_t column = 0; column < grid.columns; ++column) {
            const float x = grid.x + (float(column) + 0.5f) * grid.cellSize;
            const float z = grid.z + (float(row) + 0.5f) * grid.cellSize;
            const float along = fall.way[0] * x + fall.way[1] * z;
            const float across = -fall.way[1] * x + fall.way[0] * z;
            const std::size_t cell = grid.index(column, row);
            if (grid.refilled[cell] < middleOf(fall) && along >= foot - LandsBefore
                && along <= foot + LandsPast && across >= wide.left && across <= wide.right)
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
    for (const std::size_t cell : cells)
        grid.poured[cell] += float(discharge / area);
    return !cells.empty();
}

} // namespace neweden

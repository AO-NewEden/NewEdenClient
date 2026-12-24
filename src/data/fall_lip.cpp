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
constexpr float Shallowest = 0.1f; // metres of water that count
constexpr float Slowest = 0.5f; // metres a second that the water leaves the lip at, for its curve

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
            for (int i = 0; i <= strips; ++i)
                lip.flow.push_back(flowAt(fall, grid, water, along, left + float(i) * Step));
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

} // namespace neweden

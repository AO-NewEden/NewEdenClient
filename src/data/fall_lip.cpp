// SPDX-License-Identifier: GPL-3.0-only
#include "fall_lip.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace neweden {

namespace {

constexpr float Step = 0.5f; // metres between two places looked at
constexpr float Before = 6; // metres before the game's lip that the edge is looked for from
constexpr float Beside = 8; // metres to each side of the game's fall that the water may reach
constexpr float Over = 2; // metres along, over which the ground at the edge drops
constexpr float Drop = 1.5f; // by at least this much
constexpr float Shallowest = 0.1f; // metres of water that count
constexpr float Pushed = 3; // metres a second that the water leaves the lip at, for its curve

} // namespace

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
        if (count > 0 && right > left && drop / float(count) >= Drop)
            return FallLip{along, left, right, level / float(count)};
    }
    return std::nullopt;
}

FallGuide fallFrom(const FallGuide &fall, const FallLip &lip)
{
    FallGuide from = fall;
    const float bottom = fall.profile.back()[1];
    from.profile.assign(1, {lip.along, lip.level});
    for (float out = 1;; out += 1) {
        const float height = lip.level - 9.81f / 2 * (out / Pushed) * (out / Pushed);
        if (height <= bottom) {
            const float reach = Pushed * std::sqrt(std::max(lip.level - bottom, 0.0f) * 2 / 9.81f);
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

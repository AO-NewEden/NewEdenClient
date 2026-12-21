// SPDX-License-Identifier: GPL-3.0-only
#include "lava_vents.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <random>
#include <utility>

namespace neweden {

namespace {

constexpr float Share = 0.4f; // of the cells in lava that have one
constexpr float LeastRadius = 1.4f; // metres
constexpr float MostRadius = 3.4f;
constexpr float LeastDepth = 1; // metres of lava, all around it

// The ground's height at the nearest corner, which is close enough here.
float groundAt(const PlayfieldGround &ground, float x, float z)
{
    const auto nearest = [&ground](float place, std::uint32_t cells) {
        return std::size_t(std::clamp(std::round(place / ground.cellSize), 0.0f, float(cells)));
    };
    return ground.heights[nearest(z, ground.cellsDown) * ground.gridWidth
                          + nearest(x, ground.cellsAcross)];
}

} // namespace

LavaVents findLavaVents(const PlayfieldGround &ground, std::span<const WaterTriangle> water)
{
    std::vector<WaterTriangle> lava;
    std::ranges::copy_if(water, std::back_inserter(lava), [](const WaterTriangle &triangle) {
        return triangle.type == StillLiquid::Lava;
    });
    if (lava.empty())
        return {};

    LavaVents result;
    result.width = std::uint32_t(
            std::ceil(float(ground.cellsAcross) * ground.cellSize / LavaVents::Cell));
    result.height = std::uint32_t(
            std::ceil(float(ground.cellsDown) * ground.cellSize / LavaVents::Cell));
    result.vents.resize(std::size_t(result.width) * result.height);

    // Most cells are nowhere near lava, and looking for it takes long.
    std::vector<char> hasLava(result.vents.size());
    for (const WaterTriangle &triangle : lava) {
        const auto cells = [&triangle](std::size_t axis, std::uint32_t count) {
            const auto [low, high] = std::minmax({triangle.corners[0][axis],
                                                  triangle.corners[1][axis],
                                                  triangle.corners[2][axis]});
            const float last = float(count - 1);
            return std::pair(std::uint32_t(std::clamp(low / LavaVents::Cell, 0.0f, last)),
                             std::uint32_t(std::clamp(high / LavaVents::Cell, 0.0f, last)));
        };
        const auto [left, right] = cells(0, result.width);
        const auto [top, bottom] = cells(2, result.height);
        for (std::uint32_t row = top; row <= bottom; ++row) {
            for (std::uint32_t column = left; column <= right; ++column)
                hasLava[std::size_t(row) * result.width + column] = 1;
        }
    }

    std::minstd_rand random(1);
    const auto next = [&random] { return float(random() - random.min()) / float(random.max()); };
    bool found = false;
    for (std::uint32_t row = 0; row < result.height; ++row) {
        for (std::uint32_t column = 0; column < result.width; ++column) {
            const bool chosen = next() < Share;
            LavaVents::Vent vent;
            vent.x = (float(column) + 0.2f + 0.6f * next()) * LavaVents::Cell;
            vent.z = (float(row) + 0.2f + 0.6f * next()) * LavaVents::Cell;
            vent.radius = LeastRadius + (MostRadius - LeastRadius) * next();
            vent.chance = next();
            const std::optional<float> level =
                    chosen && hasLava[std::size_t(row) * result.width + column]
                    ? stillLevelAt(lava, vent.x, vent.z) : std::nullopt;
            if (!level)
                continue;
            vent.level = *level;
            const auto isInLava = [&](float x, float z) {
                const std::optional<float> there = stillLevelAt(lava, x, z);
                return there && *there - groundAt(ground, x, z) >= LeastDepth;
            };
            const float reach = vent.radius * 1.5f;
            if (!isInLava(vent.x, vent.z) || !isInLava(vent.x - reach, vent.z)
                || !isInLava(vent.x + reach, vent.z) || !isInLava(vent.x, vent.z - reach)
                || !isInLava(vent.x, vent.z + reach))
                continue;
            result.vents[std::size_t(row) * result.width + column] = vent;
            found = true;
        }
    }
    return found ? result : LavaVents();
}

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#include "toxic_glow.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <limits>
#include <set>
#include <utility>

namespace neweden {

namespace {

using Place = std::array<float, 3>;

constexpr float Square = 16; // metres
constexpr int Samples = 5; // along each side of a square
constexpr float AboveLiquid = 1.5f; // metres
constexpr float ShoreReach = 12; // metres

// Where the liquid shows in a square.
std::vector<Place> placesIn(const PlayfieldGround &ground, std::span<const WaterTriangle> toxic,
                            std::int32_t column, std::int32_t row)
{
    std::vector<Place> result;
    for (int i = 0; i < Samples * Samples; ++i) {
        const float x = (float(column) + (float(i % Samples) + 0.5f) / Samples) * Square;
        const float z = (float(row) + (float(i / Samples) + 0.5f) / Samples) * Square;
        const auto level = stillLevelAt(toxic, x, z);
        if (level && *level > groundHeightAt(ground, x, z))
            result.push_back({x, *level, z});
    }
    return result;
}

bool isByShore(const PlayfieldGround &ground, const Place &place)
{
    for (int i = 0; i < 8; ++i) {
        const float angle = float(i) * 0.7853982f;
        if (groundHeightAt(ground, place[0] + std::cos(angle) * ShoreReach,
                           place[2] + std::sin(angle) * ShoreReach) > place[1])
            return true;
    }
    return false;
}

} // namespace

std::vector<std::array<float, 3>> findToxicGlow(const PlayfieldGround &ground,
                                                std::span<const WaterTriangle> water)
{
    std::vector<WaterTriangle> toxic;
    std::ranges::copy_if(water, std::back_inserter(toxic), [](const WaterTriangle &triangle) {
        return triangle.type == StillLiquid::Toxic;
    });

    std::set<std::pair<std::int32_t, std::int32_t>> squares; // that may have some, row by row
    for (const WaterTriangle &triangle : toxic) {
        const auto reach = [&triangle](std::size_t axis, std::uint32_t cells, float cellSize) {
            const auto [low, high] = std::minmax({triangle.corners[0][axis],
                                                  triangle.corners[1][axis],
                                                  triangle.corners[2][axis]});
            const float side = float(cells) * cellSize;
            return std::pair(std::int32_t(std::clamp(low, 0.0f, side) / Square),
                             std::int32_t(std::clamp(high, 0.0f, side) / Square));
        };
        const auto [left, right] = reach(0, ground.cellsAcross, ground.cellSize);
        const auto [top, bottom] = reach(2, ground.cellsDown, ground.cellSize);
        for (std::int32_t row = top; row <= bottom; ++row) {
            for (std::int32_t column = left; column <= right; ++column)
                squares.emplace(row, column);
        }
    }

    std::vector<Place> result;
    for (const auto &[row, column] : squares) {
        const std::vector<Place> places = placesIn(ground, toxic, column, row);
        if (places.empty())
            continue;
        // The place nearest to their middle, which can itself lie on land.
        float x = 0;
        float z = 0;
        for (const Place &place : places) {
            x += place[0] / float(places.size());
            z += place[2] / float(places.size());
        }
        Place middle = *std::ranges::min_element(places, {}, [x, z](const Place &place) {
            return std::hypot(place[0] - x, place[2] - z);
        });
        if (!isByShore(ground, middle))
            continue;
        middle[1] += AboveLiquid;
        result.push_back(middle);
    }
    return result;
}

} // namespace neweden

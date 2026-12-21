// SPDX-License-Identifier: GPL-3.0-only
#include "toxic_glow.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace neweden;

namespace {

constexpr std::uint32_t Cells = 100;
constexpr float CellSize = 4;
constexpr float Side = Cells * CellSize;
constexpr float Level = 10;

// A round basin in the middle of high ground.
PlayfieldGround makeGround(float radius)
{
    PlayfieldGround ground;
    ground.cellsAcross = Cells;
    ground.cellsDown = Cells;
    ground.cellSize = CellSize;
    ground.gridWidth = Cells + 1;
    ground.gridHeight = Cells + 1;
    for (std::uint32_t row = 0; row <= Cells; ++row) {
        for (std::uint32_t column = 0; column <= Cells; ++column) {
            const float away = std::hypot(float(column) * CellSize - Side / 2,
                                          float(row) * CellSize - Side / 2);
            ground.heights.push_back(away < radius ? 0.0f : 2 * Level);
        }
    }
    return ground;
}

std::vector<WaterTriangle> cover(std::uint32_t type)
{
    return {{type, {{{0, Level, 0}, {Side, Level, 0}, {0, Level, Side}}}},
            {type, {{{Side, Level, 0}, {Side, Level, Side}, {0, Level, Side}}}}};
}

} // namespace

TEST_CASE("A toxic pool glows along its shore, not in its middle")
{
    constexpr float Radius = 120;
    const PlayfieldGround ground = makeGround(Radius);
    const auto lights = findToxicGlow(ground, cover(StillLiquid::Toxic));
    REQUIRE(!lights.empty());
    for (const auto &[x, height, z] : lights) {
        CHECK(height > Level);
        CHECK(groundHeightAt(ground, x, z) < Level);
        CHECK(std::hypot(x - Side / 2, z - Side / 2) > Radius / 2);
    }
}

TEST_CASE("A small toxic pool glows too")
{
    CHECK(!findToxicGlow(makeGround(8), cover(StillLiquid::Toxic)).empty());
}

TEST_CASE("Other liquids, and toxic ones under the ground, don't glow")
{
    CHECK(findToxicGlow(makeGround(120), {}).empty());
    CHECK(findToxicGlow(makeGround(120), cover(StillLiquid::Swamp)).empty());
    CHECK(findToxicGlow(makeGround(0), cover(StillLiquid::Toxic)).empty());
}

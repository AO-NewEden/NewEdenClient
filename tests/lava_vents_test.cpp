// SPDX-License-Identifier: GPL-3.0-only
#include "lava_vents.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace neweden;

namespace {

constexpr std::uint32_t Cells = 150;
constexpr float CellSize = 4;
constexpr float Side = Cells * CellSize;
constexpr float Level = 10;

// A round basin in the middle, deep enough for lava, with a flat rim just under the lava's level.
PlayfieldGround makeGround()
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
            ground.heights.push_back(away < 200 ? 0.0f : Level - 0.5f);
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

TEST_CASE("Hot spots lie in deep lava, each in its own cell")
{
    const LavaVents vents = findLavaVents(makeGround(), cover(StillLiquid::Lava));
    REQUIRE(vents.vents.size() == std::size_t(vents.width) * vents.height);
    std::size_t count = 0;
    for (std::uint32_t row = 0; row < vents.height; ++row) {
        for (std::uint32_t column = 0; column < vents.width; ++column) {
            const LavaVents::Vent &vent = vents.vents[std::size_t(row) * vents.width + column];
            if (vent.radius <= 0)
                continue;
            ++count;
            CHECK(std::floor(vent.x / LavaVents::Cell) == float(column));
            CHECK(std::floor(vent.z / LavaVents::Cell) == float(row));
            CHECK(vent.level == Level);
            CHECK(std::hypot(vent.x - Side / 2, vent.z - Side / 2) + vent.radius < 200 + CellSize);
        }
    }
    CHECK(count > 0);
}

TEST_CASE("Only lava that lies still has hot spots")
{
    CHECK(findLavaVents(makeGround(), {}).vents.empty());
    CHECK(findLavaVents(makeGround(), cover(StillLiquid::Lava + 1)).vents.empty());
    CHECK(findLavaVents(makeGround(), cover(StillLiquid::Plain)).vents.empty());
}

// SPDX-License-Identifier: GPL-3.0-only
#include "snow_free.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

using namespace neweden;

namespace {

constexpr std::uint32_t Cells = 60;
constexpr float CellSize = 4;
constexpr float Side = Cells * CellSize;
constexpr float Level = 10;
constexpr std::uint16_t PlainTexture = 100;
constexpr std::uint16_t LavaTexture = 476; // fully lava, as findCooledLava() reads it

// Padded, as in the game's records. Every tile shows PlainTexture.
PlayfieldGround makeGround(const std::function<float(float, float)> &height)
{
    PlayfieldGround ground;
    ground.cellsAcross = Cells;
    ground.cellsDown = Cells;
    ground.cellSize = CellSize;
    ground.gridWidth = Cells + 29;
    ground.gridHeight = Cells + 29;
    for (std::uint32_t row = 0; row < ground.gridHeight; ++row) {
        for (std::uint32_t column = 0; column < ground.gridWidth; ++column)
            ground.heights.push_back(height(float(column) * CellSize, float(row) * CellSize));
    }
    ground.tiles.assign(std::size_t(ground.gridWidth - 1) * (ground.gridHeight - 1), 0);
    ground.tileTextures = {PlainTexture, LavaTexture};
    return ground;
}

// A round basin in the middle of high ground.
PlayfieldGround makeBasin(float radius)
{
    return makeGround([radius](float x, float z) {
        return std::hypot(x - Side / 2, z - Side / 2) < radius ? 0.0f : 2 * Level;
    });
}

std::vector<WaterTriangle> cover(std::uint32_t type, float level = Level)
{
    return {{type, {{{0, level, 0}, {Side, level, 0}, {0, level, Side}}}},
            {type, {{{Side, level, 0}, {Side, level, Side}, {0, level, Side}}}}};
}

// Every place on a grid, with how far it is from the nearest place where isBare() is true, the
// lot of them found on a finer grid.
void forEachPlace(const std::function<bool(float, float)> &isBare,
                  const std::function<void(float, float, float)> &check)
{
    constexpr float Fine = 0.5f;
    std::vector<std::array<float, 2>> edges; // bare places beside one that isn't
    for (float z = 0; z <= Side; z += Fine) {
        for (float x = 0; x <= Side; x += Fine) {
            if (isBare(x, z)
                && (!isBare(x + Fine, z) || !isBare(x - Fine, z) || !isBare(x, z + Fine)
                    || !isBare(x, z - Fine)))
                edges.push_back({x, z});
        }
    }
    for (float z = 1.5f; z < Side; z += 3) {
        for (float x = 1.5f; x < Side; x += 3) {
            float nearest = std::numeric_limits<float>::infinity();
            if (isBare(x, z))
                nearest = 0;
            for (const auto &[edgeX, edgeZ] : edges)
                nearest = std::min(nearest, std::hypot(x - edgeX, z - edgeZ));
            check(x, z, nearest);
        }
    }
}

// The furthest from anything bare that a place may still have less than full snow: Reach, the
// margin, the fade, and the error of finding the edges on a fine grid.
constexpr float FullSnowBeyond = SnowFreeMap::Reach + SnowFreeMap::Margin + SnowFreeMap::Fade + 1;

void checkAround(const SnowFreeMap &map, const std::function<bool(float, float)> &isBare)
{
    forEachPlace(isBare, [&map](float x, float z, float distance) {
        if (distance <= SnowFreeMap::Reach)
            CHECK(map.snowAt(x, z) == 0);
        if (distance >= FullSnowBeyond)
            CHECK(map.snowAt(x, z) == 1);
    });
}

} // namespace

TEST_CASE("Snow lies everywhere on dry ground")
{
    const PlayfieldGround ground = makeBasin(40);
    const SnowFreeMap map = findSnowFree(ground, {}, SeaMap());
    REQUIRE(map.width == std::uint32_t(Side / SnowFreeMap::CellSize) + 1);
    REQUIRE(map.snow.size() == std::size_t(map.width) * map.height);
    CHECK(std::ranges::all_of(map.snow, [](std::uint8_t snow) { return snow == 255; }));
}

TEST_CASE("No snow lies within Reach of lava or acid, and full snow lies further out")
{
    const PlayfieldGround ground = makeBasin(40);
    const auto isLiquid = [&ground](float x, float z) {
        return groundHeightAt(ground, x, z) < Level;
    };
    for (const std::uint32_t type : {StillLiquid::Lava, StillLiquid::Toxic}) {
        CAPTURE(type);
        checkAround(findSnowFree(ground, cover(type), SeaMap()), isLiquid);
    }
}

TEST_CASE("Snow lies right up to the edge of other liquids, but not on them")
{
    const PlayfieldGround ground = makeBasin(40);
    const auto isLiquid = [&ground](float x, float z) {
        return groundHeightAt(ground, x, z) < Level;
    };
    const auto isDry = [&isLiquid](float x, float z) { return !isLiquid(x, z); };
    // Blending between points, and finding the edge on a fine grid.
    constexpr float Close = 2 * SnowFreeMap::CellSize + 0.5f;
    for (const std::uint32_t type : {StillLiquid::Plain, StillLiquid::Swamp, StillLiquid::Brown,
                                     StillLiquid::BlueGreen}) {
        CAPTURE(type);
        const SnowFreeMap map = findSnowFree(ground, cover(type), SeaMap());
        forEachPlace(isLiquid, [&map](float x, float z, float distance) {
            if (distance >= Close)
                CHECK(map.snowAt(x, z) == 1);
        });
        forEachPlace(isDry, [&map](float x, float z, float distance) {
            if (distance >= Close)
                CHECK(map.snowAt(x, z) == 0);
        });
    }
}

TEST_CASE("Liquid under the ground, and the marks for leaving a playfield, don't stop snow")
{
    const auto isFull = [](const SnowFreeMap &map) {
        return std::ranges::all_of(map.snow, [](std::uint8_t snow) { return snow == 255; });
    };
    CHECK(isFull(findSnowFree(makeBasin(0), cover(StillLiquid::Plain), SeaMap())));
    CHECK(isFull(findSnowFree(makeBasin(40), cover(16), SeaMap())));
}

TEST_CASE("No snow lies within Reach of the ground's painted lava")
{
    PlayfieldGround ground = makeBasin(0);
    constexpr std::uint32_t First = 25;
    constexpr std::uint32_t Last = 30;
    for (std::uint32_t row = First; row <= Last; ++row) {
        for (std::uint32_t column = First; column <= Last; ++column)
            ground.tiles[std::size_t(row) * (ground.gridWidth - 1) + column] = 1;
    }
    const auto isLava = [](float x, float z) {
        const auto inside = [](float place) {
            return place >= float(First) * CellSize && place <= float(Last + 1) * CellSize;
        };
        return inside(x) && inside(z);
    };
    checkAround(findSnowFree(ground, {}, SeaMap()), isLava);
}

TEST_CASE("No snow lies on a beach as far as the waves run up, even beyond Reach")
{
    // The land rises gently towards the east, and meets the sea at x = 100.
    const PlayfieldGround ground = makeGround([](float x, float) {
        return Level + (x - 100) * 0.04f;
    });
    const std::vector<WaterTriangle> water = cover(StillLiquid::Plain);
    const SeaMap sea = findSea(ground, water);
    REQUIRE_FALSE(sea.points.empty());

    const SnowFreeMap map = findSnowFree(ground, water, sea);
    const SnowFreeMap withoutWaves = findSnowFree(ground, water, SeaMap());
    for (float z = 20; z < Side - 20; z += 10) {
        // The waves rise the sea by up to MostRunUp, which reaches 25 m inland here.
        CHECK(map.snowAt(100 + FullSnowBeyond, z) == 0);
        CHECK(withoutWaves.snowAt(100 + FullSnowBeyond, z) == 1);
        CHECK(map.snowAt(100 + 25 + FullSnowBeyond, z) == 1);
    }
}

// SPDX-License-Identifier: GPL-3.0-only
#include "sea_map.h"

#include "model.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>

using namespace neweden;
using Catch::Approx;

namespace {

constexpr std::uint32_t Cells = 100;
constexpr float CellSize = 4;
constexpr float Side = Cells * CellSize;

PlayfieldGround makeGround(const std::function<float(float, float)> &height)
{
    PlayfieldGround ground;
    ground.cellsAcross = Cells;
    ground.cellsDown = Cells;
    ground.cellSize = CellSize;
    ground.gridWidth = Cells + 29; // padded, as in the game's records
    ground.gridHeight = Cells + 29;
    for (std::uint32_t row = 0; row < ground.gridHeight; ++row) {
        for (std::uint32_t column = 0; column < ground.gridWidth; ++column)
            ground.heights.push_back(height(float(column) * CellSize, float(row) * CellSize));
    }
    return ground;
}

std::vector<WaterTriangle> makeWater(float level, std::uint32_t type = 0)
{
    return {{type, {{{0, level, 0}, {Side, level, 0}, {0, level, Side}}}},
            {type, {{{Side, level, 0}, {Side, level, Side}, {0, level, Side}}}}};
}

const SeaMap::Point &at(const SeaMap &map, std::uint32_t column, std::uint32_t row)
{
    return map.points.at(std::size_t(row) * map.width + column);
}

// A closed box, from low to high. With a rise, its top climbs that far from its west end to its
// east end, like a ramp.
Model makeBox(std::array<float, 3> low, std::array<float, 3> high, float rise = 0)
{
    Model model;
    model.materials.emplace_back();
    Model::Part &part = model.parts.emplace_back();
    for (int corner = 0; corner < 8; ++corner) {
        Model::Vertex vertex;
        for (std::size_t axis = 0; axis < 3; ++axis)
            vertex.position[axis] = (corner >> axis) & 1 ? high[axis] : low[axis];
        if ((corner & 2) && !(corner & 1))
            vertex.position[1] -= rise;
        part.vertices.push_back(vertex);
    }
    // Two triangles for each side; which way they face doesn't matter here.
    part.corners = {0, 1, 3, 0, 3, 2, 4, 5, 7, 4, 7, 6, 0, 1, 5, 0, 5, 4,
                    2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 3, 7, 1, 7, 5};
    return model;
}

PlacedModel place(const Model &model, float x, float z, float turn = 0)
{
    PlacedObject object;
    object.position = {x, 0, z};
    object.rotation = {0, std::sin(turn / 2), 0, std::cos(turn / 2)};
    return {&model, placementOf(object)};
}

// The land rises evenly towards the east, and meets the sea at x = 250.
float beach(float x, float)
{
    return 10 + (x - 250) * 0.1f;
}

} // namespace

TEST_CASE("The sea knows its depth and the way to the shore")
{
    const SeaMap map = findSea(makeGround(beach), makeWater(10));
    REQUIRE(map.width == Cells + 1);
    REQUIRE(map.height == Cells + 1);

    for (const std::uint32_t column : {0u, 20u, 62u, 63u, 90u}) {
        const SeaMap::Point &point = at(map, column, 50);
        const float x = float(column) * CellSize;
        CHECK(point.distance == Approx(250 - x).margin(0.01));
        CHECK(point.depth == Approx((250 - x) * 0.1f).margin(0.01));
        CHECK(point.level == Approx(10));
        const SeaMap::Shore &shore = map.shores.front();
        CHECK(point.impact == Approx(shore.steepness * shore.energy).margin(0.001));
    }
    REQUIRE(map.shores.size() == Cells + 1);
    for (const SeaMap::Shore &shore : map.shores) {
        CHECK(shore.x == Approx(250).margin(0.01));
        CHECK(shore.level == Approx(10));
        CHECK(shore.steepness == Approx(0.1).margin(0.001));
    }
}

TEST_CASE("Only places on the sea or close to its shore are near it")
{
    const SeaMap map = findSea(makeGround(beach), makeWater(10));
    CHECK(map.isNear(100, 200, 20)); // in it
    CHECK(map.isNear(262, 200, 20));
    CHECK_FALSE(map.isNear(290, 200, 20));
    CHECK_FALSE(SeaMap().isNear(100, 200, 20));
}

TEST_CASE("Waves lose their force on a long shallow approach, not in deep water")
{
    // A static wall in the middle, once in deep water and once at the end of a gentle shelf
    // that rises towards it.
    const Model pillar = makeBox({-4, -5, -4}, {4, 20, 4});
    const std::vector statics{place(pillar, 200, 200)};
    const SeaMap deep = findSea(makeGround([](float, float) { return 0.0f; }), makeWater(10),
                                statics);
    const SeaMap shelf = findSea(makeGround([](float x, float z) {
        return std::max(0.0f, 9.8f - 0.05f * std::hypot(x - 200, z - 200));
    }), makeWater(10), statics);
    REQUIRE_FALSE(deep.shores.empty());
    REQUIRE_FALSE(shelf.shores.empty());
    for (const SeaMap::Shore &shore : deep.shores)
        CHECK(shore.energy > 0.9f);
    for (const SeaMap::Shore &shore : shelf.shores) {
        CHECK(shore.energy < 0.3f);
        CHECK(shore.steepness >= 2.7f); // still a wall, only the waves are spent
    }

    // On a ledge under 0.3 m of water, with the deep sea right beside it, the waves are too low
    // to throw up spray.
    const SeaMap ledge = findSea(makeGround([](float x, float z) {
        return std::max(std::abs(x - 200), std::abs(z - 200)) < 10 ? 9.7f : 0.0f;
    }), makeWater(10), statics);
    REQUIRE_FALSE(ledge.shores.empty());
    CHECK(findSpraySources(ledge, 0.2f).empty());
    CHECK_FALSE(findSpraySources(deep, 0.2f).empty());

    // On a beach, the gentler the slope, the less of the waves' force is left at the shore.
    const auto beachEnergy = [](float slope) {
        const SeaMap map = findSea(makeGround([=](float x, float) {
            return 10 + (x - 250) * slope;
        }), makeWater(10));
        return map.shores.at(map.shores.size() / 2).energy;
    };
    CHECK(beachEnergy(0.05f) < beachEnergy(0.2f));
    CHECK(beachEnergy(0.2f) < beachEnergy(1.0f));
}

TEST_CASE("The nearest shore of an island is found from every side")
{
    const auto island = [](float x, float z) {
        return 30 - std::hypot(x - Side / 2, z - Side / 2);
    };
    const SeaMap map = findSea(makeGround(island), makeWater(10));
    REQUIRE_FALSE(map.points.empty());
    for (std::uint32_t row = 0; row < map.height; row += 10) {
        for (std::uint32_t column = 0; column < map.width; column += 10) {
            const float fromMiddle = std::hypot(float(column) * CellSize - Side / 2,
                                                float(row) * CellSize - Side / 2);
            CHECK(at(map, column, row).distance == Approx(fromMiddle - 20).margin(1));
        }
    }
}

TEST_CASE("Lakes and ponds are not the sea")
{
    SECTION("a lake that doesn't reach the edge")
    {
        const auto lake = [](float x, float z) {
            return std::hypot(x - Side / 2, z - Side / 2) < 150 ? 0.0f : 20.0f;
        };
        CHECK(findSea(makeGround(lake), makeWater(10)).points.empty());
    }
    SECTION("a river that does")
    {
        const auto river = [](float x, float) { return std::abs(x - 200) < 30 ? 0.0f : 20.0f; };
        CHECK(findSea(makeGround(river), makeWater(10)).points.empty());
    }
    SECTION("a pond behind the beach")
    {
        const auto pond = [](float x, float z) {
            return std::hypot(x - 340, z - 200) < 20 ? 5.0f : beach(x, z);
        };
        const SeaMap map = findSea(makeGround(pond), makeWater(10));
        REQUIRE_FALSE(map.points.empty());
        CHECK(at(map, 85, 50).distance == SeaMap::NoSea);
        CHECK(at(map, 70, 50).distance == Approx(-30).margin(0.01)); // the sea's shore
    }
    SECTION("other liquids")
    {
        CHECK(findSea(makeGround(beach), makeWater(10, 2)).points.empty());
    }
    SECTION("a dry playfield")
    {
        CHECK(findSea(makeGround(beach), {}).points.empty());
        CHECK(findSea(makeGround(beach), makeWater(-100)).points.empty());
    }
}

TEST_CASE("The sea continues to the edge, without steps between its panels")
{
    const auto panel = [](float top, float bottom, float level) {
        return std::vector<WaterTriangle>{
                {0, {{{20, level, top}, {Side, level, top}, {20, level, bottom}}}},
                {0, {{{Side, level, top}, {Side, level, bottom}, {20, level, bottom}}}}};
    };
    std::vector<WaterTriangle> water = panel(20, 200, 10);
    const std::vector<WaterTriangle> lower = panel(200, Side - 20, 6);
    water.insert(water.end(), lower.begin(), lower.end());

    const SeaMap map = findSea(makeGround([](float x, float) { return x < 300 ? 0.f : 50.f; }), water);
    REQUIRE_FALSE(map.points.empty());
    CHECK(at(map, 0, 0).level == Approx(10));
    CHECK(at(map, 0, 0).distance > 0);
    CHECK(at(map, 0, Cells).level == Approx(6));
    for (std::uint32_t row = 0; row < Cells; ++row)
        CHECK(std::abs(at(map, 30, row + 1).level - at(map, 30, row).level) < 0.5f);
}

TEST_CASE("A sea without any land has no shore")
{
    const SeaMap map = findSea(makeGround([](float, float) { return 0.0f; }), makeWater(10));
    REQUIRE_FALSE(map.points.empty());
    CHECK(map.shores.empty());
    CHECK(std::ranges::all_of(map.points, [](const SeaMap::Point &point) {
        return std::isfinite(point.distance) && point.distance > Side && point.depth == 10;
    }));
}

TEST_CASE("A static standing in the sea is a steep shore, with no sea inside it")
{
    const auto flat = [](float, float) { return 0.0f; };
    const Model hull = makeBox({-20, -2, -12}, {20, 15, 12}); // like a ship lying in the water
    for (const float turn : {0.0f, 0.5f, 1.2f}) {
        const std::vector<PlacedModel> statics{place(hull, 200, 200, turn)};
        const SeaMap map = findSea(makeGround(flat), makeWater(10), statics);
        REQUIRE_FALSE(map.shores.empty());
        for (const SeaMap::Shore &shore : map.shores) {
            CHECK(std::hypot(shore.x - 200, shore.z - 200) < 30);
            CHECK(shore.steepness >= 1.1f); // a wall that waves hit
        }
        // Its middle is cut off from the open sea, which reaches up to it from every side.
        CHECK(at(map, 50, 50).distance <= 0);
        for (const auto [column, row] : {std::pair(50u, 40u), std::pair(50u, 60u),
                                         std::pair(40u, 50u), std::pair(60u, 50u)})
            CHECK(at(map, column, row).distance > 0);
        // The depth is always down to the real ground, which the wet sand is drawn on.
        for (const SeaMap::Point &point : map.points) {
            if (point.distance != SeaMap::NoSea)
                CHECK(point.depth == Approx(10));
        }
        // Its shore is nearer than its middle.
        CHECK(at(map, 50, 30).distance > 0);
        CHECK(at(map, 50, 30).distance < std::hypot(200.0f - 50 * CellSize, 200.0f - 30 * CellSize));
    }
}

TEST_CASE("Every static that cuts the water counts, however thin, and no other")
{
    const auto flat = [](float, float) { return 0.0f; };
    const Model pylon = makeBox({-0.3f, -1, -0.3f}, {0.3f, 14, 0.3f});
    const Model above = makeBox({-10, 11, -10}, {10, 20, 10}); // a deck over the water
    const Model below = makeBox({-10, 1, -10}, {10, 8, 10}); // a wreck under it

    const SeaMap thin = findSea(makeGround(flat), makeWater(10), std::vector{place(pylon, 201, 199)});
    CHECK_FALSE(thin.shores.empty());

    const SeaMap open = findSea(makeGround(flat), makeWater(10),
                                std::vector{place(above, 200, 200), place(below, 100, 100)});
    CHECK(open.shores.empty());
}

TEST_CASE("A static's shore is as steep as its surface where it meets the water")
{
    const auto flat = [](float, float) { return 0.0f; };
    // A ramp 40 m long whose top climbs from 8 to 16 m, out of the sea at x = 190, with walls at
    // its sides and its east end.
    const Model ramp = makeBox({-20, 5, -10}, {20, 16, 10}, 8);
    const SeaMap map = findSea(makeGround(flat), makeWater(10), std::vector{place(ramp, 200, 200)});
    const auto nearest = [&](float x, float z) {
        return *std::ranges::min_element(map.shores, {}, [&](const SeaMap::Shore &shore) {
            return std::hypot(shore.x - x, shore.z - z);
        });
    };
    CHECK(nearest(186, 200).steepness == Approx(0.2f).margin(0.01)); // waves wash up it
    // Its sides are walls that waves hit with full spray, from 70 degrees.
    const float fullSpray = std::tan(70 * std::numbers::pi_v<float> / 180);
    CHECK(nearest(205, 214).steepness >= fullSpray);
    CHECK(nearest(224, 200).steepness >= fullSpray);
}

TEST_CASE("Only the part of a static above the ground counts")
{
    // The beach meets the sea at x = 250 and rises 0.1 m for each metre. Next to the water, out of
    // the calm sea but within the run-up, stand a trunk and a rock half buried in the sand.
    const Model trunk = makeBox({-0.3f, 0, -0.3f}, {0.3f, 6, 0.3f});
    const Model boulder = makeBox({-3, -6, -3}, {3, 3, 3});
    const Model buried = makeBox({-3, -6, -3}, {3, -0.5f, 3}); // all of it under the sand
    PlacedObject object;
    object.position = {252, 10.2f, 200};
    const PlacedModel palm{&trunk, placementOf(object)};
    object.position = {254, 10.4f, 200};
    const PlacedModel rock{&boulder, placementOf(object)};
    const PlacedModel hidden{&buried, placementOf(object)};

    const SeaMap bare = findSea(makeGround(beach), makeWater(10));
    const auto nearest = [](const SeaMap &map) {
        return *std::ranges::min_element(map.shores, {}, [](const SeaMap::Shore &shore) {
            return std::hypot(shore.x - 250, shore.z - 200);
        });
    };

    // What sticks out of the sand is a wall, but only the run-up reaches it, with less force than
    // the waves have where the beach meets the sea.
    for (const PlacedModel &placed : {palm, rock}) {
        const SeaMap with = findSea(makeGround(beach), makeWater(10), std::vector{placed});
        CHECK(nearest(with).steepness >= 2.7f);
        CHECK(nearest(with).energy < nearest(bare).energy);
    }

    // What is buried changes nothing. On a bank that rises from 5 to 20 m between the map's points
    // at x = 248 and 252, a post at x = 249.8 is under the ground, though the point nearest to it
    // lies in the sea.
    const auto bank = [](float x, float) { return x < 250 ? 5.0f : 20.0f; };
    const Model post = makeBox({-0.1f, 0, -0.1f}, {0.1f, 11, 0.1f});
    const auto same = [](const SeaMap &a, const SeaMap &b) {
        REQUIRE(a.shores.size() == b.shores.size());
        for (std::size_t i = 0; i < a.shores.size(); ++i) {
            CHECK(a.shores[i].x == Approx(b.shores[i].x));
            CHECK(a.shores[i].steepness == Approx(b.shores[i].steepness));
            CHECK(a.shores[i].energy == Approx(b.shores[i].energy));
        }
        CHECK(a.room == b.room);
    };
    // The water's depth counts where the static stands, not at the map's nearest point: the same
    // post, out of the ground and closer to the sea, stands in 1.25 m of water, not in 5 m. That
    // is half of what the largest waves need.
    const Model tall = makeBox({-0.1f, 0, -0.1f}, {0.1f, 30, 0.1f});
    const SeaMap shallow = findSea(makeGround(bank), makeWater(10),
                                   std::vector{place(tall, 249.1f, 200)});
    CHECK(nearest(shallow).steepness >= 2.7f);
    CHECK(nearest(shallow).energy <= 1.25f / SeaMap::BreakingDepth);

    same(findSea(makeGround(beach), makeWater(10), std::vector{hidden}), bare);
    same(findSea(makeGround(bank), makeWater(10), std::vector{place(post, 249.8f, 200)}),
         findSea(makeGround(bank), makeWater(10)));
}

TEST_CASE("A wave crest throws up one spray where it hits something")
{
    const auto flat = [](float, float) { return 0.0f; };
    const Model rock = makeBox({-2, -5, -2}, {2, 18, 2}); // out of the sea at 10 m
    const Model ramp = makeBox({-20, 5, -10}, {20, 16, 10}, 8); // gentle in front, walls at its sides
    const SeaMap map = findSea(makeGround(flat), makeWater(10),
                               std::vector{place(rock, 100, 100), place(ramp, 250, 250)});

    const std::vector<SpraySource> sources = findSpraySources(map, 0.05f);
    std::vector<int> times(map.shores.size());
    for (const SpraySource &source : sources) {
        REQUIRE_FALSE(source.shores.empty());
        CHECK(source.strength >= 0.05f);
        CHECK(source.strength <= 1.0f);
        const SeaMap::Shore &first = map.shores.at(source.shores.front());
        for (const std::size_t i : source.shores) {
            ++times.at(i);
            CHECK(std::hypot(map.shores[i].x - first.x, map.shores[i].z - first.z)
                  <= SpraySource::Reach);
        }
    }
    for (std::size_t i = 0; i < map.shores.size(); ++i) {
        const bool steep = map.shores[i].steepness >= SpraySource::LeastSteepness;
        CHECK(times[i] == (steep && map.shores[i].energy >= 0.05f ? 1 : 0));
    }

    // The rock is small enough for one.
    const auto atRock = std::ranges::count_if(sources, [](const SpraySource &source) {
        return std::hypot(source.x - 100, source.z - 100) < 10;
    });
    CHECK(atRock == 1);
}

TEST_CASE("Waves can't rise through a static above the water")
{
    const auto flat = [](float, float) { return 0.0f; };
    const Model deck = makeBox({-10, 11, -10}, {10, 12, 10}); // its underside 1 m above the sea
    const Model wreck = makeBox({-10, 1, -10}, {10, 8, 10}); // all under water
    const Model cloud = makeBox({-10, 30, -10}, {10, 40, 10}); // far above any wave
    const SeaMap map = findSea(makeGround(flat), makeWater(10),
                               std::vector{place(deck, 200, 200), place(wreck, 100, 100),
                                           place(cloud, 300, 300)});
    REQUIRE(map.room.size() == std::size_t(map.roomWidth) * map.roomHeight);
    const auto roomAt = [&](float x, float z) {
        return map.room.at(std::size_t(z / SeaMap::RoomCell) * map.roomWidth
                           + std::size_t(x / SeaMap::RoomCell));
    };
    CHECK(roomAt(200, 200) == Approx(1));
    CHECK(roomAt(195, 207) == Approx(1));
    CHECK(roomAt(215, 200) == SeaMap::MostRise);
    CHECK(roomAt(100, 100) == SeaMap::MostRise);
    CHECK(roomAt(300, 300) == SeaMap::MostRise);
    CHECK(std::ranges::all_of(map.room, [](float room) {
        return room >= 0 && room <= SeaMap::MostRise;
    }));
}

TEST_CASE("The sea never shows in a hollow behind higher ground or a static")
{
    // A flat beach from x = 250, low enough for the waves to run up, and a hollow at x = 300 to
    // 316 that they could reach too, unless something is in the way. Past x = 320 the land rises.
    const auto ground = [](float hollow, float ridge) {
        return makeGround([=](float x, float) {
            if (x < 250)
                return 10 + (x - 250) * 0.1f;
            if (x < 270)
                return 10.2f;
            if (x < 290)
                return ridge;
            return x < 320 ? hollow : 13.0f;
        });
    };
    // The sea's panels end at x = 260, so the hollow is land, as in the game.
    const std::vector<WaterTriangle> water{{0, {{{0, 10, 0}, {260, 10, 0}, {0, 10, Side}}}},
                                           {0, {{{260, 10, 0}, {260, 10, Side}, {0, 10, Side}}}}};
    const auto seaIn = [](const SeaMap &map) {
        for (const std::uint32_t column : {76u, 77u, 78u}) { // x = 304 to 312
            if (at(map, column, 50).distance == SeaMap::NoSea)
                return false;
        }
        return true;
    };

    const SeaMap open = findSea(ground(10.5f, 10.2f), water);
    CHECK(at(open, 64, 50).distance < 0); // the beach, x = 256
    CHECK(at(open, 64, 50).distance != SeaMap::NoSea);
    CHECK(seaIn(open));

    // Behind a ridge 3 m high.
    CHECK_FALSE(seaIn(findSea(ground(10.5f, 13), water)));

    // Behind a sea wall standing on the beach. The sea still reaches the wall itself.
    const Model wall = makeBox({-2, 9, -1000}, {2, 14, 1000});
    const SeaMap walled =
            findSea(ground(10.5f, 10.2f), water, std::vector{place(wall, 280, 200)});
    CHECK_FALSE(seaIn(walled));
    for (const std::uint32_t column : {68u, 69u, 70u}) // x = 272 to 280
        CHECK(at(walled, column, 50).distance != SeaMap::NoSea);

    // Below the calm sea: the sea's panels don't cover it, so it's dry land, also where a rock
    // stands in it.
    CHECK_FALSE(seaIn(findSea(ground(8, 10.2f), water)));
    const Model rock = makeBox({-3, 7, -3}, {3, 12, 3});
    CHECK_FALSE(seaIn(findSea(ground(8, 10.2f), water, std::vector{place(rock, 308, 200)})));
}

TEST_CASE("Water far outside the playfield is harmless")
{
    const float far = 1e30f;
    const std::vector<WaterTriangle> water{
            {0, {{{-far, 10, -far}, {far, 10, -far}, {0, 10, far}}}},
            {0, {{{-900, 10, -900}, {-800, 10, -900}, {-900, 10, -800}}}}};
    const SeaMap map = findSea(makeGround(beach), water);
    CHECK(std::ranges::all_of(map.points, [](const SeaMap::Point &point) {
        return std::isfinite(point.level) && std::isfinite(point.distance);
    }));
}

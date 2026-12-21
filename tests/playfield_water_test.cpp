// SPDX-License-Identifier: GPL-3.0-only
// Uses small playfield records made here, never files from the game.
#include "playfield_water.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <bit>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

using namespace neweden;

namespace {

using Point = std::array<float, 3>;

std::string little(std::uint32_t value, int bytes = 4)
{
    std::string text;
    for (int i = 0; i < bytes; ++i)
        text += char(value >> (8 * i));
    return text;
}

std::string surface(std::uint32_t flags, const std::vector<Point> &points,
                    const std::vector<int> &corners)
{
    std::string data = little(flags) + little(std::uint32_t(points.size()));
    for (const Point &point : points) {
        for (const float value : point)
            data += little(std::bit_cast<std::uint32_t>(value));
    }
    data += little(std::uint32_t(corners.size() / 3));
    for (const int corner : corners)
        data += little(std::uint32_t(corner), 2);
    return data;
}

struct TestPlayfield
{
    std::uint32_t version = 9;
    std::uint32_t ground = 565; // the same as the playfield's number if it is outdoors
    std::vector<std::string> surfaces;

    std::string record() const
    {
        std::string data = std::string(12, '\0') + little(version) + little(565)
                + std::string(32, 'n') + little(ground) + little(0) + little(2); // two zones
        if (version > 8)
            data += std::string(44, '\xff');
        data += little(0) + little(2) + std::string(2 * 44, '\xff'); // the second has attractors
        data += little(std::uint32_t(surfaces.size()));
        for (const std::string &text : surfaces)
            data += text;
        return data;
    }
};

std::optional<std::vector<WaterTriangle>> read(const std::string &record, std::string &error)
{
    return readPlayfieldWater(std::as_bytes(std::span(record)), error);
}

const std::vector<Point> Square{{0, 5, 0}, {0, 5, 8}, {8, 5, 8}, {8, 5, 0}};

} // namespace

TEST_CASE("Still water is fanned out from its middle")
{
    TestPlayfield test;
    test.version = GENERATE(8u, 9u);
    test.surfaces = {surface(0xffe0, Square, {0, 1, 2, 0, 2, 3})}; // higher bits aren't the type

    std::string error;
    const auto water = read(test.record(), error);
    INFO(error);
    REQUIRE(water);
    REQUIRE(water->size() == Square.size());
    for (std::size_t i = 0; i < Square.size(); ++i) {
        CHECK((*water)[i].type == 0);
        CHECK((*water)[i].corners[0] == Point{4, 5, 4});
        CHECK((*water)[i].corners[1] == Square[i]);
        CHECK((*water)[i].corners[2] == Square[(i + 1) % Square.size()]);
    }
}

TEST_CASE("Falling water and single triangles keep their own corners")
{
    const std::vector<Point> triangle(Square.begin(), Square.begin() + 3);
    TestPlayfield test;
    test.surfaces = {surface(1, Square, {3, 1, 2}), surface(6, triangle, {2, 1, 0})};

    std::string error;
    const auto water = read(test.record(), error);
    INFO(error);
    REQUIRE(water);
    REQUIRE(water->size() == 2);
    CHECK((*water)[0].type == 1);
    CHECK((*water)[0].corners == std::array{Square[3], Square[1], Square[2]});
    CHECK((*water)[1].type == 6);
    CHECK((*water)[1].corners == std::array{Square[2], Square[1], Square[0]});
}

TEST_CASE("Falling liquid runs downhill, all of a fall the same way")
{
    using Way = std::array<float, 2>;
    const auto directions = [](const std::vector<WaterTriangle> &pieces, float alike = -1) {
        return flowDirections(pieces, findFalls(pieces, alike));
    };
    // A slope that falls towards the east, in two triangles that face opposite ways.
    const Point a{0, 9, 0}, b{0, 9, 8}, c{8, 1, 0}, d{8, 1, 8};
    // Another that falls towards the south, and shares no corner with it.
    const Point e{50, 5, 9}, f{60, 5, 9}, g{50, 1, 3};
    const std::vector<WaterTriangle> water{
            {3, {a, b, c}}, {3, {b, c, d}}, {3, {e, f, g}}, {2, {a, b, c}}};
    CHECK(directions(water) == std::vector<Way>{{1, 0}, {1, 0}, {0, -1}, {0, 0}});

    // A piece that leans another way still runs with the rest of its fall.
    const Point h{8, 0, 12};
    const auto bent = directions({{3, {a, b, c}}, {3, {b, c, d}}, {3, {c, d, h}}});
    CHECK(bent[0] == bent[1]);
    CHECK(bent[0] == bent[2]);
    CHECK(bent[0][0] > 0.9f);

    CHECK(directions({{3, {Point{0, 5, 0}, Point{0, 5, 8}, Point{8, 5, 0}}}})
          == std::vector<Way>{{0, 0}});
}

TEST_CASE("A fall around a cliff can be split into parts that run alike")
{
    // One part falls towards the east, the other towards the north, and they share an edge.
    const Point a{0, 9, 0}, b{0, 9, 8}, c{8, 1, 0}, d{8, 1, 8}, e{0, 1, 16};
    const std::vector<WaterTriangle> water{{1, {a, b, c}}, {1, {b, c, d}}, {1, {b, d, e}}};
    const auto whole = findFalls(water);
    CHECK(whole[0] == whole[1]);
    CHECK(whole[0] == whole[2]);
    const auto parts = findFalls(water, 0.8f);
    CHECK(parts[0] == parts[1]);
    CHECK(parts[0] != parts[2]);
}

TEST_CASE("The distance to water is measured across the map")
{
    const Point a{0, 5, 0}, b{0, 9, 8}, c{8, 7, 0};
    for (const auto &corners : {std::array{a, b, c}, std::array{c, b, a}}) {
        const WaterTriangle triangle{0, corners};
        CHECK(distanceTo(triangle, 2, 2) == 0);
        CHECK(distanceTo(triangle, 4, -3) == 3); // beside an edge
        CHECK(distanceTo(triangle, -3, -4) == 5); // beyond a corner
    }
    CHECK(distanceTo({0, {a, a, a}}, 3, 4) == 5); // no area
}

TEST_CASE("A dry playfield has no water")
{
    std::string error;
    const auto water = read(TestPlayfield().record(), error);
    REQUIRE(water);
    CHECK(water->empty());
}

TEST_CASE("A damaged playfield record is refused")
{
    std::string error;
    TestPlayfield test;

    SECTION("cut off anywhere")
    {
        test.surfaces = {surface(1, Square, {0, 1, 2})};
        const std::string record = test.record();
        for (std::size_t size = 0; size < record.size(); ++size)
            CHECK_FALSE(read(record.substr(0, size), error));
    }
    SECTION("a corner that doesn't exist")
    {
        test.surfaces = {surface(1, Square, {0, 1, 4})};
        CHECK_FALSE(read(test.record(), error));
    }
    SECTION("an impossible position")
    {
        test.surfaces = {surface(0, {{0, std::numeric_limits<float>::infinity(), 0}}, {})};
        CHECK_FALSE(read(test.record(), error));
    }
    SECTION("more points than the record can hold")
    {
        test.surfaces = {little(0) + little(0xffffffff)};
        CHECK_FALSE(read(test.record(), error));
    }
    SECTION("indoors")
    {
        test.ground = 0;
        CHECK_FALSE(read(test.record(), error));
    }
    CHECK_FALSE(error.empty());
}

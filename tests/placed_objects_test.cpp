// SPDX-License-Identifier: GPL-3.0-only
// Uses small files made here, never files from the game.
#include "placed_objects.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <bit>
#include <cmath>
#include <limits>

using namespace neweden;
using Catch::Approx;

namespace {

struct File
{
    std::string data;

    File &number(std::uint32_t value, int size)
    {
        for (int i = 0; i < size; ++i)
            data += char(value >> (8 * i));
        return *this;
    }

    File &position(float x, float y, float z)
    {
        for (const float value : {x, y, z})
            number(std::bit_cast<std::uint32_t>(value), 4);
        return *this;
    }
};

// Without texture swaps. Scale 90 stands for 1.
std::string object(std::uint32_t model, float x, std::uint32_t flags, std::uint32_t scale = 90)
{
    return File().position(x, 2, 3).number(flags, 4).number(model, 4).number(scale, 1)
            .number(0, 1).data;
}

std::string list(const std::vector<std::string> &objects)
{
    std::string result = File().number(std::uint32_t(objects.size()), 2).data;
    for (const std::string &object : objects)
        result += object;
    return result;
}

const std::string Nothing = File().number(0, 2).data;

std::string zone(const std::string &first, const std::string &lights = Nothing)
{
    return Nothing + first + Nothing + Nothing + Nothing + lights;
}

std::string commonPart(const std::string &objects)
{
    return File().number(std::uint32_t(objects.size() + 4), 4).data + objects + Nothing + Nothing;
}

std::string placements(const std::string &common, const std::vector<std::string> &zones)
{
    File file;
    file.number(1, 4);
    std::size_t position = 4 + zones.size() * 4 + common.size();
    for (const std::string &zone : zones) {
        file.number(std::uint32_t(position), 4);
        position += zone.size();
    }
    file.data += common;
    for (const std::string &zone : zones)
        file.data += zone;
    return file.data;
}

std::optional<PlacedObjects> read(const std::string &file, std::string &error)
{
    return readPlacedObjects(std::as_bytes(std::span(file)), error);
}

PlacedObjects readGood(const std::string &file)
{
    std::string error;
    const auto result = read(file, error);
    INFO(error);
    REQUIRE(result);
    return *result;
}

std::uint32_t turn(std::uint32_t aroundY, int aroundX, std::uint32_t aroundZ)
{
    return ((aroundZ * 360 + aroundY) * 180 + std::uint32_t(aroundX + 90)) << 7;
}

std::array<float, 3> turned(const std::array<float, 4> &q, const std::array<float, 3> &v)
{
    const auto [x, y, z, w] = q;
    const float a = 2 * (x * v[0] + y * v[1] + z * v[2]);
    const float b = w * w - x * x - y * y - z * z;
    return {a * x + b * v[0] + 2 * w * (y * v[2] - z * v[1]),
            a * y + b * v[1] + 2 * w * (z * v[0] - x * v[2]),
            a * z + b * v[2] + 2 * w * (x * v[1] - y * v[0])};
}

void checkDirection(const std::array<float, 3> &a, const std::array<float, 3> &b)
{
    for (std::size_t i = 0; i < a.size(); ++i)
        CHECK(a[i] == Approx(b[i]).margin(0.0001));
}

const std::uint32_t Upright = turn(0, 0, 0);

} // namespace

TEST_CASE("Objects of the whole playfield and of every zone are read")
{
    const auto result = readGood(placements(
            commonPart(list({object(10, 1, Upright)})),
            {zone(list({object(11, 2, Upright), object(0, 3, Upright), object(12, 4, Upright, 40)})),
             zone(Nothing), zone(list({object(13, 5, Upright)}))}));
    REQUIRE(result.objects.size() == 4); // the one without a model is left out
    CHECK(result.objects[0].model == 10);
    CHECK(result.objects[1].model == 11);
    CHECK(result.objects[2].model == 12);
    CHECK(result.objects[3].model == 13);
    CHECK(result.objects[3].position == std::array{5.0f, 2.0f, 3.0f});
    CHECK(result.objects[0].scale == Approx(1));
    CHECK(result.objects[2].scale == Approx(0.5));
    CHECK(result.objects[0].stretch == 1);
    CHECK(result.objects[0].shear == 0);
    CHECK(result.objects[0].color == 0xffffff);
    CHECK(result.lights.empty());
}

TEST_CASE("Objects turn around y, then x, then z")
{
    const auto rotation = [](std::uint32_t flags) {
        return readGood(placements("", {zone(list({object(1, 0, flags)}))})).objects.at(0).rotation;
    };
    checkDirection(turned(rotation(Upright), {1, 2, 3}), {1, 2, 3});
    checkDirection(turned(rotation(turn(90, 0, 0)), {0, 0, 1}), {1, 0, 0});
    checkDirection(turned(rotation(turn(0, 30, 0)), {0, 0, 1}), {0, -0.5f, 0.866025f});
    checkDirection(turned(rotation(turn(0, 0, 90)), {1, 0, 0}), {0, 1, 0});
    // First to x, where turning around x changes nothing, then up.
    checkDirection(turned(rotation(turn(90, 45, 90)), {0, 0, 1}), {0, 1, 0});
    // Around x by 90 degrees has a range of its own.
    checkDirection(turned(rotation(0x163f500 << 7), {0, 0, 1}), {0, -1, 0});
    checkDirection(turned(rotation((0x163f500 + 90) << 7), {1, 0, 0}), {0, 1, 0});
    checkDirection(turned(rotation((0x163f500 - 180) << 7), {0, 0, 1}), {0, 1, 0});
}

TEST_CASE("Sheared objects have a turn, a stretch and a shear")
{
    const std::uint32_t packed = (150 * 211 + 60) * 630 + 630 / 2;
    const auto object = readGood(placements(
            "", {zone(list({::object(1, 0, packed << 7 | 1)}))})).objects.at(0);
    checkDirection(turned(object.rotation, {0, 0, 1}), {0, 0, -1});
    CHECK(object.stretch == Approx(1.1));
    CHECK(object.shear == Approx(0.25));
}

TEST_CASE("Objects can have their own textures and colour")
{
    File file;
    file.position(0, 0, 0).number(Upright | 4, 4).number(1, 4).number(90, 1).number(3, 1);
    file.number(0b101, 4).number(700, 4).number(701, 4); // parts 0 and 2
    file.number(0b1, 4).number(702, 4); // part 32
    file.number(0x123456, 4);
    const auto object = readGood(placements("", {zone(list({file.data}))})).objects.at(0);
    REQUIRE(object.textures.size() == 3);
    CHECK((object.textures[0].part == 0 && object.textures[0].texture == 700));
    CHECK((object.textures[1].part == 2 && object.textures[1].texture == 701));
    CHECK((object.textures[2].part == 32 && object.textures[2].texture == 702));
    CHECK(object.color == 0x123456);
}

TEST_CASE("Lights are read")
{
    const auto light = [](std::uint32_t flags) {
        return File().position(4, 5, 6).number(Upright, 4).number(flags, 1).number(255, 1)
                .number(128, 1).number(0, 1);
    };
    File spot = light(4 | 0x40);
    spot.number(30, 2).number(150, 2).number(5000, 2).number(20000, 2).number(45, 2).number(90, 2);
    File hidden = light(2 | 0x80);
    hidden.number(0, 4).number(0, 4);
    const auto lights = readGood(placements(
            "", {zone(Nothing, list({light(1).data, spot.data, hidden.data}))})).lights;
    REQUIRE(lights.size() == 2); // the original doesn't draw the hidden one
    CHECK(lights[0].kind == std::uint8_t(PlacedLight::Kind::Directional));
    CHECK(lights[0].color == std::array<std::uint8_t, 3>{255, 128, 0});
    CHECK(lights[1].kind == std::uint8_t(PlacedLight::Kind::Spot));
    CHECK(lights[1].position == std::array{4.0f, 5.0f, 6.0f});
    CHECK(lights[1].range == 30);
    CHECK(lights[1].falloff[0] == Approx(1.5));
    CHECK(lights[1].falloff[1] == Approx(0.5));
    CHECK(lights[1].falloff[2] == Approx(2));
    CHECK((lights[1].innerAngle == 45 && lights[1].outerAngle == 90));
}

TEST_CASE("Damaged object placements are refused")
{
    const std::string good = placements(commonPart(list({object(10, 1, Upright)})),
                                        {zone(list({object(11, 2, Upright)})), zone(Nothing)});
    readGood(good);
    std::string error;

    SECTION("cut off anywhere")
    {
        for (std::size_t size = 0; size < good.size(); ++size) {
            CAPTURE(size);
            error.clear();
            CHECK_FALSE(read(good.substr(0, size), error));
            CHECK_FALSE(error.empty());
        }
    }
    SECTION("more than expected")
    {
        CHECK_FALSE(read(good + "x", error));
    }
    SECTION("another version")
    {
        CHECK_FALSE(read("\x02" + good.substr(1), error));
    }
    SECTION("a position that isn't a number")
    {
        const float bad = std::numeric_limits<float>::quiet_NaN();
        CHECK_FALSE(read(placements("", {zone(list({object(1, bad, Upright)}))}), error));
    }
    SECTION("texture swaps without any parts")
    {
        File file;
        file.position(0, 0, 0).number(Upright, 4).number(1, 4).number(90, 1).number(255, 1);
        file.data += std::string(4000, '\0');
        CHECK_FALSE(read(placements("", {zone(list({file.data}))}), error));
    }
}

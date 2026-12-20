// SPDX-License-Identifier: GPL-3.0-only
// Uses small archives made here, never records from the game.
#include "object_archive.h"

#include <catch2/catch_test_macros.hpp>

#include <bit>

using namespace neweden;
using Type = ObjectArchive::Type;

namespace {

std::string number(std::uint32_t value)
{
    std::string result;
    for (int shift = 0; shift < 32; shift += 8)
        result += char(value >> shift);
    return result;
}

std::string real(float value)
{
    return number(std::bit_cast<std::uint32_t>(value));
}

std::string sized(const std::string &data)
{
    return number(std::uint32_t(data.size())) + data;
}

std::string field(const std::string &symbol, Type type, std::uint32_t valueSize,
                  const std::string &values)
{
    return symbol + number(std::uint32_t(type)) + number(valueSize) + sized(values);
}

std::string object(const std::vector<std::string> &fields)
{
    std::string data = number(1) + number(std::uint32_t(fields.size()));
    for (const std::string &field : fields)
        data += field;
    return sized(data);
}

// Symbols 0 to 4, then as many more as needed to reach the two larger kinds of index.
std::string symbols()
{
    std::string data = number(0x4100);
    for (const char *name : {"__class_id__", "Building", "height", "parts", "note"})
        data += std::string("0\0", 2) + name + '\0';
    for (int i = 5; i < 0x4100; ++i)
        data += std::string("more\0", 5) + "s" + std::to_string(i) + '\0';
    return data;
}

std::string archive(const std::string &root, const std::vector<std::string> &objects)
{
    std::string data = number(1) + symbols() + number(std::uint32_t(objects.size())) + root;
    for (const std::string &object : objects)
        data += object;
    return data;
}

std::string building()
{
    const auto symbol = [](int index) { return std::string(1, char(index)); };
    return object({
            field(symbol(0), Type::Int32, 4, number(1)),
            field(symbol(2), Type::Float, 4, real(2.5f) + real(-1)),
            field(symbol(3), Type::Object, 4, number(0) + number(0xffffffff)),
            field(symbol(4), Type::Text, 0, sized("door") + sized(std::string("a\0b", 3)) + sized("")),
            field("\x81\x2c", Type::Data, 0, sized("xyz")), // symbol 300
            field(std::string("\xc0\x00\x40\x01", 4), Type::Vector3, 12, // symbol 0x4001
                  real(1) + real(2) + real(3)),
    });
}

std::optional<ObjectArchive> read(const std::string &data, std::string &error)
{
    return ObjectArchive::read(std::as_bytes(std::span(data)), error);
}

} // namespace

TEST_CASE("An archive's objects and fields are read")
{
    std::string data = archive(object({field("\x03", Type::Object, 4, number(1))}),
                               {object({}), building()});
    const std::size_t size = data.size();
    data += "something else";
    std::string error;
    const auto result = read(data, error);
    INFO(error);
    REQUIRE(result);
    CHECK(result->size() == size);
    CHECK(result->root().className.empty());
    CHECK(result->root().integer("parts") == 1);
    REQUIRE(result->objects().size() == 2);

    const auto *building = result->object(result->root().integer("parts"));
    REQUIRE(building);
    CHECK(building->className == "Building");
    CHECK(building->reals("height") == std::vector{2.5f, -1.0f});
    CHECK(building->integers("parts") == std::vector{0, -1});
    CHECK(building->texts("note") == std::vector<std::string_view>{"door", "a", ""});
    const auto contents = building->data("s300");
    REQUIRE(contents.size() == 1);
    CHECK(contents[0].size() == 3);
    CHECK(building->reals("s" + std::to_string(0x4001)) == std::vector{1.0f, 2.0f, 3.0f});
    REQUIRE(building->field("s300"));
    CHECK(building->field("s300")->prefix == "more");
}

TEST_CASE("Missing objects, fields and types are harmless")
{
    const std::string data = archive(object({}), {building()});
    std::string error;
    const auto result = read(data, error);
    REQUIRE(result);
    CHECK_FALSE(result->object(-1));
    CHECK_FALSE(result->object(1));
    const auto &building = result->objects()[0];
    CHECK_FALSE(building.field("width"));
    CHECK(building.integers("width").empty());
    CHECK(building.integers("height").empty()); // has another type
    CHECK(building.reals("parts").empty());
    CHECK(building.texts("s300").empty());
    CHECK(building.data("note").empty());
    CHECK(building.integer("width", 7) == 7);
}

TEST_CASE("Damaged archives are refused")
{
    const std::string good = archive(object({}), {building()});
    std::string error;
    REQUIRE(read(good, error));

    SECTION("cut off")
    {
        const std::size_t objects = good.size() - building().size() - object({}).size();
        for (std::size_t size = 0; size < good.size(); size += size < objects ? 997 : 1) {
            CAPTURE(size);
            error.clear();
            CHECK_FALSE(read(good.substr(0, size), error));
            CHECK_FALSE(error.empty());
        }
    }
    SECTION("another version")
    {
        CHECK_FALSE(read("\x02" + good.substr(1), error));
    }
    SECTION("far more objects than data")
    {
        CHECK_FALSE(read(number(1) + symbols() + number(0xffffffff) + object({}), error));
    }
    SECTION("a symbol that doesn't exist")
    {
        const std::string index("\xc0\x00\x41\x00", 4);
        CHECK_FALSE(read(archive(object({field(index, Type::Int32, 4, number(1))}), {}), error));
    }
    SECTION("values that don't fill their field")
    {
        CHECK_FALSE(read(archive(object({field("\x03", Type::Vector3, 12, real(1))}), {}), error));
        CHECK_FALSE(read(archive(object({field("\x03", Type::Data, 0, number(9) + "x")}), {}),
                         error));
    }
}

// SPDX-License-Identifier: GPL-3.0-only
#include "name_table.h"

#include <catch2/catch_test_macros.hpp>

#include <string_view>
#include <vector>

using namespace neweden;

namespace {

void add(std::vector<std::byte> &record, std::uint32_t number)
{
    for (int shift = 0; shift < 32; shift += 8)
        record.push_back(std::byte(number >> shift));
}

void add(std::vector<std::byte> &record, std::uint32_t id, std::string_view name)
{
    add(record, id);
    add(record, std::uint32_t(name.size() + 1));
    for (const char character : name)
        record.push_back(std::byte(character));
    record.push_back(std::byte(0));
}

std::vector<std::byte> twoTypes()
{
    std::vector<std::byte> record;
    for (const std::uint32_t number : {1000010u, 1u, 1u, 2u}) // its header, and how many types
        add(record, number);
    add(record, 50);
    add(record, 2);
    add(record, 7, "tree.big.abiff");
    add(record, 8, "sign: 50% off/new");
    add(record, 60);
    add(record, 1);
    add(record, 7, ".abiff");
    return record;
}

} // namespace

TEST_CASE("Each type of record has names of its own")
{
    std::string error;
    const auto table = readNameTable(twoTypes(), error);
    REQUIRE(table);
    CHECK(table->names.size() == 3);
    CHECK(table->names.at({50, 7}) == "tree.big.abiff");
    CHECK(table->names.at({60, 7}) == ".abiff");
}

TEST_CASE("A name for people has nothing in it that a node's name can't have")
{
    std::string error;
    const auto table = readNameTable(twoTypes(), error);
    REQUIRE(table);
    CHECK(plainName(*table, 50, 7) == "tree_big");
    CHECK(plainName(*table, 50, 8) == "sign__50__off_new");
    CHECK(plainName(*table, 60, 7) == "unnamed"); // only an ending
    CHECK(plainName(*table, 60, 8) == "unnamed"); // it isn't listed
}

TEST_CASE("Objects are numbered for each model, in the order of their file")
{
    NameTable table;
    table.names[{1010001, 5}] = "palm.abiff";
    table.names[{1010001, 6}] = "palm.abiff"; // another model of the same name
    std::vector<PlacedObject> objects;
    for (const std::uint32_t model : {5u, 6u, 5u, 9u}) {
        objects.emplace_back();
        objects.back().model = model;
    }
    const auto names = placedNames(objects, table);
    REQUIRE(names.size() == objects.size());
    CHECK(names[0].group == "palm 5");
    CHECK(names[0].name == "palm 1");
    CHECK(names[1].group == "palm 6");
    CHECK(names[1].name == "palm 1");
    CHECK(names[2].group == "palm 5");
    CHECK(names[2].name == "palm 2");
    CHECK(names[3].group == "unnamed 9");
    CHECK(names[3].name == "unnamed 1");
}

TEST_CASE("A list of names that is cut off anywhere is reported")
{
    const std::vector<std::byte> record = twoTypes();
    for (std::size_t size = 0; size < record.size(); ++size) {
        std::string error;
        CHECK_FALSE(readNameTable(std::span(record).first(size), error));
        CHECK_FALSE(error.empty());
    }
}

// SPDX-License-Identifier: GPL-3.0-only
#include "misplaced.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>

using namespace neweden;

TEST_CASE("Only the misplaced object is taken away")
{
    const auto object = [](std::uint32_t model, float x) {
        PlacedObject result;
        result.model = model;
        result.position = {x, 30, 100};
        return result;
    };
    std::vector<PlacedObject> objects{object(7, 50), object(7, 52), object(8, 50)};
    std::string error;
    const auto wrong = readMisplaced("# A sign\r\n\r\n  remove 7 at 50.1 30.1 99.9\r\n", error);
    REQUIRE(wrong);
    removeMisplaced(*wrong, objects);
    REQUIRE(objects.size() == 2);
    REQUIRE(objects[0].position[0] == 52); // the same model, elsewhere
    REQUIRE(objects[1].model == 8); // another one, at the same place
}

TEST_CASE("A mistake in a playfield's changes is reported with its line")
{
    for (const char *line : {"remove 7", "remove 7 at 1 2", "remove 7 at 1 2 3 4", "remove x at 1 2 3",
                             "remove 7 in 1 2 3", "delete 7 at 1 2 3"}) {
        std::string error;
        REQUIRE_FALSE(readMisplaced(std::string("# One\n") + line, error));
        REQUIRE(error.starts_with("line 2 "));
    }
}

TEST_CASE("All the changes that we ship can be read")
{
    for (const auto &entry : std::filesystem::directory_iterator(CHANGES_FOLDER)) {
        INFO(entry.path().string());
        std::ifstream file(entry.path(), std::ios::binary);
        const std::string text{std::istreambuf_iterator<char>(file), {}};
        std::string error;
        const auto changes = readMisplaced(text, error);
        INFO(error);
        REQUIRE(changes);
        REQUIRE_FALSE(changes->empty());
    }
}

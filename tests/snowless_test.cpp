// SPDX-License-Identifier: GPL-3.0-only
#include "snowless.h"

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <iterator>

using namespace neweden;

TEST_CASE("The playfields without snow are read, with their comments left out")
{
    std::string error;
    const auto playfields = readSnowless("# Hot\r\n\r\n  no-snow 12  # a desert\r\nno-snow 7\n", error);
    REQUIRE(playfields);
    CHECK(*playfields == std::vector<std::uint32_t>{12, 7});
}

TEST_CASE("A mistake in the list of playfields without snow is reported with its line")
{
    for (const char *line : {"no-snow", "no-snow x", "no-snow 1 2", "snow 1"}) {
        std::string error;
        REQUIRE_FALSE(readSnowless(std::string("# One\n") + line, error));
        REQUIRE(error.starts_with("line 2 "));
    }
}

TEST_CASE("The list of playfields without snow that we ship can be read")
{
    std::ifstream file(SNOWLESS_FILE, std::ios::binary);
    REQUIRE(file);
    const std::string text{std::istreambuf_iterator<char>(file), {}};
    std::string error;
    const auto playfields = readSnowless(text, error);
    INFO(error);
    REQUIRE(playfields);
    REQUIRE_FALSE(playfields->empty());
}

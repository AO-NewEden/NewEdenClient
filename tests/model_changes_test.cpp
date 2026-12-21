// SPDX-License-Identifier: GPL-3.0-only
#include "model_changes.h"

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <iterator>

using namespace neweden;

TEST_CASE("Only the listed parts of the listed model change")
{
    std::string error;
    const auto changes = readModelChanges(
            "# A sign\r\n\r\n  separate 7 part 1\r\none-sided 7 part 2\nseparate 8 part 0\n"
            "separate 7 part 9\n",
            error);
    REQUIRE(changes);
    Model model;
    model.parts.resize(3);
    applyModelChanges(changes->parts, 7, model);
    CHECK_FALSE(model.parts[0].isSeparate); // listed for another model
    CHECK(model.parts[1].isSeparate);
    CHECK_FALSE(model.parts[1].isOneSided);
    CHECK(model.parts[2].isSeparate); // one-sided parts are separate too
    CHECK(model.parts[2].isOneSided);
    CHECK(changes->glowingTextures.empty());
}

TEST_CASE("Glowing textures are read as they are listed")
{
    std::string error;
    const auto changes = readModelChanges("glow texture 12\n# A sign\nglow texture 5\n", error);
    REQUIRE(changes);
    CHECK(changes->glowingTextures == std::vector<std::uint32_t>{12, 5});
    CHECK(changes->parts.empty());
}

TEST_CASE("A mistake in the model changes is reported with its line")
{
    for (const char *line : {"separate 7", "separate 7 part", "separate 7 part 1 2",
                             "separate x part 1", "separate 7 piece 1", "remove 7 part 1",
                             "glow 5", "glow texture", "glow texture 5 6", "glow model 5"}) {
        std::string error;
        REQUIRE_FALSE(readModelChanges(std::string("# One\n") + line, error));
        REQUIRE(error.starts_with("line 2 "));
    }
}

TEST_CASE("The model changes that we ship can be read")
{
    std::ifstream file(MODEL_CHANGES_FILE, std::ios::binary);
    REQUIRE(file);
    const std::string text{std::istreambuf_iterator<char>(file), {}};
    std::string error;
    const auto changes = readModelChanges(text, error);
    INFO(error);
    REQUIRE(changes);
    REQUIRE((!changes->parts.empty() || !changes->glowingTextures.empty()));
}

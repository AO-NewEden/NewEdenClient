// SPDX-License-Identifier: GPL-3.0-only
#include "fall_stream.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>

using namespace neweden;
using Catch::Approx;

namespace {

constexpr float Middle = 50;

// Water comes over a lip at x = 20 and 30 metres high, runs east, and meets a pool at 10 at x = 60.
const FallCourse Course{{1, 0}, 20, 60, Middle - 12, Middle + 12, Middle - 12, Middle + 12, 30, 10};

// Ground of 100 by 100 metres.
PlayfieldGround makeGround(const std::function<float(float x, float z)> &height)
{
    PlayfieldGround ground;
    ground.cellsAcross = 100;
    ground.cellsDown = 100;
    ground.cellSize = 1;
    ground.gridWidth = 101;
    ground.gridHeight = 101;
    for (int z = 0; z <= 100; ++z) {
        for (int x = 0; x <= 100; ++x)
            ground.heights.push_back(height(float(x), float(z)));
    }
    return ground;
}

float slope(float x) // from just below one pool to just below the other
{
    return std::clamp(29.0f - (x - 20) / 2, 9.0f, 29.0f);
}

// A valley whose sides rise half a metre for each metre.
const PlayfieldGround Valley = makeGround(
        [](float x, float z) { return slope(x) + std::abs(z - Middle) / 2; });

} // namespace

TEST_CASE("A fall's water gathers in the channel, and lies level across it")
{
    const auto stream = findFallStream(Valley, Course);
    REQUIRE(stream);
    CHECK(stream->sidesOf(0)); // at the lip
    for (std::size_t row = 15; row < 35; ++row) {
        const auto sides = stream->sidesOf(row);
        REQUIRE(sides);
        CHECK(sides->first < Middle);
        CHECK(sides->first > Middle - 10);
        CHECK(sides->second > Middle);
        CHECK(sides->second < Middle + 10);
        const float along = stream->begin + float(row) * stream->step;
        const auto middle = stream->heightAt(along, Middle);
        const auto aside = stream->heightAt(along, sides->second);
        REQUIRE(middle);
        REQUIRE(aside);
        CHECK(*middle > groundHeightAt(Valley, along, Middle));
        // The water rises less towards its side than the ground.
        CHECK(std::abs(*aside - *middle) < (sides->second - Middle) / 2 * 0.8f);
    }
}

TEST_CASE("A fall's water never runs uphill, and ends at its pool's level")
{
    const auto stream = findFallStream(Valley, Course);
    REQUIRE(stream);
    float last = Course.top + 0.01f;
    for (float along = Course.begin; along <= stream->landing; along += 1) {
        const auto height = stream->heightAt(along, Middle);
        REQUIRE(height);
        CHECK(*height <= last + 0.01f);
        CHECK(*height >= Course.foot - 0.01f);
        last = *height;
    }
    CHECK(last == Approx(Course.foot).margin(1));
}

TEST_CASE("Water leaves the ground in an arc where that drops away")
{
    const PlayfieldGround cliff = makeGround([](float x, float) { return x < 30 ? 29.0f : 9.0f; });
    const auto stream = findFallStream(cliff, Course);
    REQUIRE(stream);
    const auto near = stream->heightAt(32, Middle);
    const auto far = stream->heightAt(35, Middle);
    REQUIRE(near);
    REQUIRE(far);
    CHECK(*near > 20);
    CHECK(*far < *near);
    CHECK(stream->landing < Course.end);
}

TEST_CASE("No water comes over a lip that lies below the ground")
{
    const PlayfieldGround high = makeGround([](float, float) { return 40.0f; });
    CHECK_FALSE(findFallStream(high, Course));
}

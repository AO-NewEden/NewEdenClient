// SPDX-License-Identifier: GPL-3.0-only
#include "cirrus_map.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstdlib>

using namespace neweden;

namespace {

constexpr std::uint32_t Size = 256;

std::vector<std::byte> paint(CirrusKind kind, bool backwards)
{
    CirrusPainter painter(kind, Size);
    for (std::size_t i = 0; i < painter.count(); ++i)
        painter.paint(backwards ? painter.count() - 1 - i : i);
    return painter.map();
}

} // namespace

TEST_CASE("The map of the clouds doesn't depend on the order they are painted in")
{
    const CirrusKind kind = GENERATE(CirrusKind::Bands, CirrusKind::Feathers);
    CHECK(paint(kind, false) == paint(kind, true));
}

TEST_CASE("Cirrus clouds leave most of the sky clear")
{
    const auto map = paint(GENERATE(CirrusKind::Bands, CirrusKind::Feathers), false);
    REQUIRE(map.size() == std::size_t(Size) * Size);
    CHECK(std::ranges::count(map, std::byte(0)) > std::ptrdiff_t(map.size() / 4));
    CHECK(std::ranges::count_if(map, [](std::byte ice) { return ice > std::byte(100); }) > 100);
}

TEST_CASE("The map of the clouds goes on over its edges")
{
    // The first and the last column are neighbours, so they are as alike as other neighbours.
    const auto map = paint(GENERATE(CirrusKind::Bands, CirrusKind::Feathers), false);
    const auto differenceAfter = [&map](std::uint32_t column) {
        int sum = 0;
        for (std::size_t row = 0; row < Size; ++row)
            sum += std::abs(std::to_integer<int>(map[row * Size + column])
                            - std::to_integer<int>(map[row * Size + (column + 1) % Size]));
        return sum;
    };
    int most = 0;
    for (std::uint32_t column = 0; column + 1 < Size; ++column)
        most = std::max(most, differenceAfter(column));
    CHECK(differenceAfter(Size - 1) <= most);
}

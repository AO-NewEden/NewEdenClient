// SPDX-License-Identifier: GPL-3.0-only
#include "fall_sheet.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace neweden;
using Catch::Approx;

namespace {

LiquidCorner cornerAt(float x, float height, float z)
{
    LiquidCorner corner;
    corner.place = {x, height, z};
    return corner;
}

// A river's plane from (0, 0) to (20, 20), sloping up from 30 to 31 along x, in two triangles.
std::vector<LiquidCorner> riverPlane()
{
    const LiquidCorner a = cornerAt(0, 30, 0), b = cornerAt(20, 31, 0), c = cornerAt(20, 31, 20),
                       d = cornerAt(0, 30, 20);
    return {a, b, c, a, c, d};
}

float heightAt(float x)
{
    return 30 + x / 20;
}

// A sheet running along x: from the cut at x = 12, between z = 6 and z = 11.
FallSheetFrame sheetFrame()
{
    return {{1, 0}, {6, 7.5f, 9, 11}, {12, 13, 14.5f}, 30.5f};
}

float areaOf(std::span<const LiquidCorner> corners)
{
    float area = 0;
    for (std::size_t i = 0; i + 2 < corners.size(); i += 3) {
        const auto &a = corners[i].place, &b = corners[i + 1].place, &c = corners[i + 2].place;
        area += std::abs((b[0] - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (b[2] - a[2])) / 2;
    }
    return area;
}

bool hasCornerAt(std::span<const LiquidCorner> corners, float x, float z)
{
    for (const LiquidCorner &corner : corners) {
        if (std::abs(corner.place[0] - x) < 1e-3f && std::abs(corner.place[2] - z) < 1e-3f) {
            CHECK(corner.place[1] == Approx(heightAt(x)).margin(1e-4));
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("The river's plane is cut away where the sheet lies, and only there")
{
    const std::vector<LiquidCorner> cut = cutAroundSheet(riverPlane(), sheetFrame());
    // Across 5 m wide and from x = 12 to the plane's end at 20: 40 square metres go.
    CHECK(areaOf(cut) == Approx(areaOf(riverPlane()) - 5 * 8));
    for (std::size_t i = 0; i + 2 < cut.size(); i += 3) {
        const float x = (cut[i].place[0] + cut[i + 1].place[0] + cut[i + 2].place[0]) / 3;
        const float z = (cut[i].place[2] + cut[i + 1].place[2] + cut[i + 2].place[2]) / 3;
        CHECK_FALSE((x > 12 && z > 6 && z < 11));
    }
}

TEST_CASE("Where the plane is cut, its corners are the sheet's own vertices")
{
    const FallSheetFrame frame = sheetFrame();
    const std::vector<LiquidCorner> cut = cutAroundSheet(riverPlane(), frame);
    for (const float column : frame.columns)
        CHECK(hasCornerAt(cut, frame.rows.front(), column));
    for (const float row : frame.rows) {
        CHECK(hasCornerAt(cut, row, frame.columns.front()));
        CHECK(hasCornerAt(cut, row, frame.columns.back()));
    }
}

TEST_CASE("The pool the fall runs into is left whole, though it lies beyond the cut")
{
    std::vector<LiquidCorner> pool;
    for (LiquidCorner corner : riverPlane()) {
        corner.place[1] = 10;
        pool.push_back(corner);
    }
    const std::vector<LiquidCorner> cut = cutAroundSheet(pool, sheetFrame());
    CHECK(areaOf(cut) == Approx(areaOf(pool)));
}

TEST_CASE("A plane that the sheet doesn't reach is left as it is")
{
    FallSheetFrame frame = sheetFrame();
    frame.rows = {30, 31};
    const std::vector<LiquidCorner> cut = cutAroundSheet(riverPlane(), frame);
    CHECK(areaOf(cut) == Approx(areaOf(riverPlane())));
}

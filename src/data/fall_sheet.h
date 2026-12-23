// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "liquid_shape.h"

#include <array>
#include <span>
#include <vector>

namespace neweden {

// Where the sheet that draws a simulated fall's water lies on the plane of the river it runs
// from. Along is a place's distance along the fall's way (way's x and z with the place's), across
// its distance across it ((-z, x) with the place's), in the game's coordinates. The sheet covers
// what lies beyond rows.front() along, between columns.front() and columns.back() across: from
// the cut in the river's plane over the lip and down the fall.
struct FallSheetFrame
{
    std::array<float, 2> way{};
    std::vector<float> columns; // across, from one side to the other: where its vertices are
    std::vector<float> rows; // along, from the cut to the lip: its rows on the river's plane
    // The river's level: only triangles near it are cut, not the pool the fall runs into.
    float level = 0;
};

// The liquid's triangles (three corners each, as buildLiquidShape() makes them) without what the
// sheet covers. Where they are cut, their edge has a corner at each of the sheet's columns along
// the cut, and at each of its rows along its sides, at the plane's own height there, so that the
// sheet's vertices and theirs are the same and the two are one surface.
std::vector<LiquidCorner> cutAroundSheet(std::span<const LiquidCorner> corners,
                                         const FallSheetFrame &frame);

} // namespace neweden

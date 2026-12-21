// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "playfield_ground.h"

#include <array>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace neweden {

// Where a fall begins and ends. Along counts metres the way it runs across the map, and across
// metres to its side: a place is at way * along + (-way[1], way[0]) * across.
struct FallCourse
{
    std::array<float, 2> way{1, 0};
    float begin = 0; // along, at its lip
    float end = 0;
    float left = 0; // across, of all of it
    float right = 0;
    float lipLeft = 0; // of its lip only
    float lipRight = 0;
    float top = 0; // the pools' levels
    float foot = 0;
};

// How the water of a fall runs over the ground, as a grid of heights.
//
// The game's falls are flat cards that hang above their channel, or cut into its banks. Here the
// water finds its own way down: it gathers in the channel, lies level across it, runs over what is
// just below, and leaves the ground in an arc where that drops away.
struct FallStream
{
    std::array<float, 2> way{1, 0};
    float begin = 0; // along, of the first row
    float left = 0; // across, of the first column
    float step = 1; // metres between two of them
    std::size_t rows = 0;
    std::size_t columns = 0;
    std::vector<float> heights; // row by row; NaN far from any water
    std::vector<char> wet; // those beside the water are in the ground, so that it has a shore
    float landing = 0; // along, where it reaches the pool's level

    std::size_t index(std::size_t row, std::size_t column) const { return row * columns + column; }
    std::array<float, 2> placeOf(std::size_t row, std::size_t column) const; // x and z
    // Nothing where there is no water near.
    std::optional<float> heightAt(float along, float across) const;
    // How far to the side the water of a row begins and ends. Nothing if it's dry.
    std::optional<std::pair<float, float>> sidesOf(std::size_t row) const;
};

// Nothing if no water gets over the lip.
std::optional<FallStream> findFallStream(const PlayfieldGround &ground, const FallCourse &course);

} // namespace neweden

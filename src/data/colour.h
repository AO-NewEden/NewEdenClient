// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "working_colour.h"

#include <array>

namespace neweden {

// A linear sRGB colour in the working space where the scene is lit.
inline std::array<float, 3> toWorkingColour(const std::array<float, 3> &linearSrgb)
{
    std::array<float, 3> result{};
    for (std::size_t row = 0; row < 3; ++row) {
        for (std::size_t column = 0; column < 3; ++column)
            result[row] += ToWorkingColour[row][column] * linearSrgb[column];
    }
    return result;
}

} // namespace neweden

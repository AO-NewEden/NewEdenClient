// SPDX-License-Identifier: GPL-3.0-only
// Written by tools/colour from OpenColorIO's built-in configuration cg-config-v2.2.0_aces-v1.3_ocio-v2.4.
#pragma once

#include <array>

namespace neweden {

// From linear sRGB colours to ACEScg, where the scene is lit, and back.
inline constexpr std::array<std::array<float, 3>, 3> ToWorkingColour{{
        {0.613097429f, 0.339523137f, 0.047379453f},
        {0.070193723f, 0.916353881f, 0.013452399f},
        {0.020615593f, 0.109569773f, 0.869814634f},
}};
inline constexpr std::array<std::array<float, 3>, 3> FromWorkingColour{{
        {1.705050945f, -0.621792138f, -0.083258875f},
        {-0.130256414f, 1.140804768f, -0.010548319f},
        {-0.024003357f, -0.128968969f, 1.152972341f},
}};

} // namespace neweden

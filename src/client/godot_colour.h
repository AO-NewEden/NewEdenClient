// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "colour.h"

#include <godot_cpp/variant/color.hpp>

namespace neweden {

// For colours Godot takes as sRGB (lights, ambient light, fog, material colours): an sRGB colour
// moved into the working space where the scene is lit, still sRGB-encoded for Godot.
inline godot::Color workingColour(const godot::Color &srgb)
{
    const godot::Color linear = srgb.srgb_to_linear();
    const std::array<float, 3> working = toWorkingColour({linear.r, linear.g, linear.b});
    return godot::Color(working[0], working[1], working[2], srgb.a).linear_to_srgb();
}

} // namespace neweden

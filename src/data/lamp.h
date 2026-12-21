// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "model.h"
#include "texture_cache.h"

#include <array>
#include <cstdint>
#include <vector>

namespace neweden {

// Where a lamp's light comes from, in its model's coordinates.
struct LampLight
{
    std::array<float, 3> position{}; // just in front of the cover, on the side that it faces
    float area = 0; // of the cover, in square metres
    std::uint32_t texture = 0; // the cover's ObjectTexture
};

// Whether an ObjectTexture shows the lit cover of a lamp. The materials' emissive colours don't tell:
// the poles of lamps have one too.
bool isLampCover(std::uint32_t texture);

// One light for each part of the model that is a lamp's cover.
std::vector<LampLight> lampLightsOf(const Model &model);

// The colour of the light that a cover with this picture gives: the average of its bright parts,
// without its frame. White if it has none.
std::array<float, 3> lampColour(const TextureImage &cover);

} // namespace neweden

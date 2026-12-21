// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "model.h"

#include <cstdint>

namespace neweden {

// Gives a pipe, straight or bent, new texture places: x is how far around it a point is, from 0 to
// 1, and y how far along it, in metres from its lowest open end, which is at start. Its triangles
// must form one ring of corners after another, with nothing at the lowest end. Returns false, and
// changes nothing, if they don't.
bool wrapPipe(Model::Part &pipe, float start = 0);

// Some pipes of the original are painted with the picture of a flat wall, smeared around them. Makes
// them parts of their own, wrapped by wrapPipe(), with a material that is a rustyPipe. The id is the
// model's; most have none.
void separatePipes(std::uint32_t id, Model &model);

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "mipmaps.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace neweden {

// Compresses a texture's mipmaps, from makeMipmaps(), into the contents of a DDS file. Empty if they
// aren't a complete set.
std::vector<std::byte> makeDds(std::span<const TextureImage> mipmaps, TextureUse use);

} // namespace neweden

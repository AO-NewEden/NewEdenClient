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

// The contents of a DDS file with a texture array: textures of the same size and use as its layers,
// each compressed as makeDds() does, its mipmaps behind each other, but without a header. Mipmaps is
// how many each has. Empty if the layers aren't all of one length, or there are none.
std::vector<std::byte> makeDdsArray(std::uint32_t width, std::uint32_t height,
                                    std::uint32_t mipmaps,
                                    std::span<const std::span<const std::byte>> layers,
                                    TextureUse use);

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "texture_compressor.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace neweden {

// Rows of RGBA pixels, one byte for each channel.
struct TextureImage
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::byte> pixels;
};

// Makes every smaller version of a texture, down to a single pixel. The first one is the texture
// itself, stretched if its sides aren't a multiple of 4, which compressed textures need.
//
// - Colours are averaged as light, and transparent pixels don't tint their neighbours.
// - Normals stay one unit long.
// - Textures with holes, such as leaves and fences, are drawn where their alpha reaches a cutoff.
//   Given that cutoff, the same share of the texture stays solid at every size. 0 is for the rest.
//
// Empty if the pixels don't match the size, or the texture is too large for graphics cards.
std::vector<TextureImage> makeMipmaps(const TextureImage &image, TextureUse use,
                                      std::uint8_t cutoff = 0);

} // namespace neweden

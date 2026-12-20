// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace neweden {

// The formats graphics cards read directly. Each stores blocks of 4 x 4 pixels.
enum class BlockFormat { Bc4, Bc5, Bc7 };

enum class TextureUse {
    Color, // BC7, tuned for the eye
    PackedValues, // BC7, all four channels equally exact: roughness, metal and shading
    NormalMap, // BC5, red and green only
    HeightMap, // BC4, red only
};

BlockFormat blockFormat(TextureUse use);
std::size_t blockSize(BlockFormat format); // in bytes

// Compresses rows of RGBA pixels, one byte for each channel. Sizes that aren't a multiple of 4 are
// filled up with the pixels along the edge. Empty if the pixels don't match the size.
//
// Can be called from several threads at once.
std::vector<std::byte> compressTexture(std::span<const std::byte> pixels, std::uint32_t width,
                                       std::uint32_t height, TextureUse use);

} // namespace neweden

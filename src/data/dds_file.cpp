// SPDX-License-Identifier: GPL-3.0-only
#include "dds_file.h"

#include <algorithm>
#include <array>

namespace neweden {

namespace {

// The format's numbers for the graphics card's formats (DXGI_FORMAT).
std::uint32_t formatNumber(TextureUse use)
{
    switch (use) {
    case TextureUse::Color:
        return 99; // BC7_UNORM_SRGB
    case TextureUse::PackedValues:
        return 98; // BC7_UNORM
    case TextureUse::NormalMap:
        return 83; // BC5_UNORM
    case TextureUse::HeightMap:
        break;
    }
    return 80; // BC4_UNORM
}

// The file's mark, its main header, and the extension that newer formats such as BC7 need.
std::vector<std::byte> makeHeader(std::uint32_t width, std::uint32_t height, std::uint32_t count,
                                  std::uint32_t firstSize, TextureUse use,
                                  std::uint32_t layers = 1)
{
    constexpr std::uint32_t Mark = 0x20534444; // "DDS "
    constexpr std::uint32_t Dx10 = 0x30315844; // "DX10"
    constexpr std::uint32_t Contents = 0x1 | 0x2 | 0x4 | 0x1000 // caps, height, width, format
            | 0x20000 | 0x80000; // number of mipmaps, size of the first one
    constexpr std::uint32_t FourCharacterFormat = 0x4;
    constexpr std::uint32_t Caps = 0x8 | 0x1000 | 0x400000; // several parts, texture, mipmaps
    constexpr std::uint32_t FlatTexture = 3;

    const std::array<std::uint32_t, 37> values = {
            Mark,
            124, Contents, height, width, firstSize, 0, count, // sizes; no depth
            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, // unused
            32, FourCharacterFormat, Dx10, 0, 0, 0, 0, 0, // pixel format
            Caps, 0, 0, 0, 0,
            formatNumber(use), FlatTexture, 0, layers, 0,
    };
    std::vector<std::byte> header;
    for (const std::uint32_t value : values) {
        for (int shift = 0; shift < 32; shift += 8)
            header.push_back(std::byte(value >> shift));
    }
    return header;
}

bool isComplete(std::span<const TextureImage> mipmaps)
{
    if (mipmaps.empty() || mipmaps.front().width % 4 != 0 || mipmaps.front().height % 4 != 0)
        return false;
    for (std::size_t i = 1; i < mipmaps.size(); ++i) {
        if (mipmaps[i].width != std::max(1u, mipmaps[i - 1].width / 2)
            || mipmaps[i].height != std::max(1u, mipmaps[i - 1].height / 2))
            return false;
    }
    return mipmaps.back().width == 1 && mipmaps.back().height == 1;
}

} // namespace

std::vector<std::byte> makeDds(std::span<const TextureImage> mipmaps, TextureUse use)
{
    if (!isComplete(mipmaps))
        return {};

    std::vector<std::byte> file;
    for (const TextureImage &mipmap : mipmaps) {
        const auto blocks = compressTexture(mipmap.pixels, mipmap.width, mipmap.height, use);
        if (blocks.empty())
            return {};
        if (file.empty())
            file = makeHeader(mipmap.width, mipmap.height, std::uint32_t(mipmaps.size()),
                              std::uint32_t(blocks.size()), use);
        file.insert(file.end(), blocks.begin(), blocks.end());
    }
    return file;
}

std::vector<std::byte> makeDdsArray(std::uint32_t width, std::uint32_t height,
                                    std::uint32_t mipmaps,
                                    std::span<const std::span<const std::byte>> layers,
                                    TextureUse use)
{
    if (layers.empty() || layers.front().empty()
        || std::ranges::any_of(layers, [&](std::span<const std::byte> layer) {
               return layer.size() != layers.front().size();
           }))
        return {};
    const std::uint32_t blockSize = use == TextureUse::HeightMap ? 8 : 16; // of 4 by 4 pixels
    std::vector<std::byte> file = makeHeader(width, height, mipmaps,
                                             (width + 3) / 4 * ((height + 3) / 4) * blockSize, use,
                                             std::uint32_t(layers.size()));
    for (const std::span<const std::byte> layer : layers)
        file.insert(file.end(), layer.begin(), layer.end());
    return file;
}

} // namespace neweden

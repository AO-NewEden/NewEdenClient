// SPDX-License-Identifier: GPL-3.0-only
#include "texture_compressor.h"

#include <bc7enc.h>
#include <rgbcx.h>

#include <algorithm>
#include <array>
#include <cstring>

namespace neweden {

namespace {

constexpr std::uint32_t Side = 4; // of a block, in pixels
constexpr std::size_t PixelSize = 4; // in bytes

using Block = std::array<std::uint8_t, Side * Side * PixelSize>;

Block readBlock(std::span<const std::byte> pixels, std::uint32_t width, std::uint32_t height,
                std::uint32_t left, std::uint32_t top)
{
    Block block;
    std::uint8_t *target = block.data();
    for (std::uint32_t y = 0; y < Side; ++y) {
        const std::size_t row = std::min(top + y, height - 1);
        for (std::uint32_t x = 0; x < Side; ++x) {
            const std::size_t column = std::min(left + x, width - 1);
            std::memcpy(target, &pixels[(row * width + column) * PixelSize], PixelSize);
            target += PixelSize;
        }
    }
    return block;
}

// Fills the encoders' tables. Only the first call does, and other threads wait for it.
void prepareEncoders()
{
    static const bool ready = [] {
        bc7enc_compress_block_init();
        rgbcx::init();
        return true;
    }();
    static_cast<void>(ready);
}

bc7enc_compress_block_params bc7Settings(TextureUse use)
{
    bc7enc_compress_block_params settings;
    bc7enc_compress_block_params_init(&settings);
    if (use == TextureUse::PackedValues)
        bc7enc_compress_block_params_init_linear_weights(&settings);
    return settings;
}

} // namespace

BlockFormat blockFormat(TextureUse use)
{
    switch (use) {
    case TextureUse::NormalMap:
        return BlockFormat::Bc5;
    case TextureUse::HeightMap:
        return BlockFormat::Bc4;
    case TextureUse::Color:
    case TextureUse::PackedValues:
        break;
    }
    return BlockFormat::Bc7;
}

std::size_t blockSize(BlockFormat format)
{
    return format == BlockFormat::Bc4 ? 8 : 16;
}

std::vector<std::byte> compressTexture(std::span<const std::byte> pixels, std::uint32_t width,
                                       std::uint32_t height, TextureUse use)
{
    // Divides, because multiplying two sizes from a damaged file could overflow.
    const std::size_t count = pixels.size() / PixelSize;
    if (width == 0 || height == 0 || pixels.size() % PixelSize != 0 || count % width != 0
        || count / width != height)
        return {};

    prepareEncoders();
    const BlockFormat format = blockFormat(use);
    const std::size_t size = blockSize(format);
    const std::size_t across = (std::size_t(width) + Side - 1) / Side;
    const std::size_t down = (std::size_t(height) + Side - 1) / Side;
    const bc7enc_compress_block_params settings = bc7Settings(use);

    std::vector<std::byte> blocks(across * down * size);
    std::byte *target = blocks.data();
    for (std::uint32_t top = 0; top < height; top += Side) {
        for (std::uint32_t left = 0; left < width; left += Side) {
            const Block block = readBlock(pixels, width, height, left, top);
            switch (format) {
            case BlockFormat::Bc4:
                rgbcx::encode_bc4_hq(target, block.data());
                break;
            case BlockFormat::Bc5:
                rgbcx::encode_bc5_hq(target, block.data());
                break;
            case BlockFormat::Bc7:
                bc7enc_compress_block(target, block.data(), &settings);
                break;
            }
            target += size;
        }
    }
    return blocks;
}

} // namespace neweden

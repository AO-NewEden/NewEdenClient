// SPDX-License-Identifier: GPL-3.0-only
#include "mipmaps.h"

#include "colour.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <utility>

namespace neweden {

namespace {

constexpr std::uint32_t LargestSide = 16384;
constexpr std::uint32_t BlockSide = 4;

using Pixel = std::array<float, 4>;

// Colours as light in the working space, normals from -1 to 1, everything else from 0 to 1.
struct Level
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<Pixel> pixels;
};

float toLight(float value)
{
    return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
}

float fromLight(float value)
{
    return value <= 0.0031308f ? value * 12.92f : 1.055f * std::pow(value, 1 / 2.4f) - 0.055f;
}

std::byte toByte(float value)
{
    return std::byte(std::lround(std::clamp(value, 0.0f, 1.0f) * 255));
}

Level readImage(const TextureImage &image, TextureUse use)
{
    std::array<float, 256> light;
    for (std::size_t i = 0; i < light.size(); ++i)
        light[i] = toLight(float(i) / 255);

    Level level{image.width, image.height, std::vector<Pixel>(image.pixels.size() / 4)};
    const std::byte *source = image.pixels.data();
    for (Pixel &pixel : level.pixels) {
        for (float &value : pixel)
            value = float(std::to_integer<int>(*source++)) / 255;
        if (use == TextureUse::Color) {
            std::array<float, 3> rgb{};
            for (int i = 0; i < 3; ++i)
                rgb[std::size_t(i)] = light[std::to_integer<std::size_t>(source[i - 4])];
            rgb = toWorkingColour(rgb);
            std::copy(rgb.begin(), rgb.end(), pixel.begin());
        } else if (use == TextureUse::NormalMap) {
            // Only red and green are kept in the end, so blue always follows from them.
            const float x = pixel[0] * 2 - 1;
            const float y = pixel[1] * 2 - 1;
            pixel = {x, y, std::sqrt(std::max(0.0f, 1 - x * x - y * y)), 1};
        }
    }
    return level;
}

TextureImage writeImage(const Level &level, TextureUse use)
{
    TextureImage image{level.width, level.height, {}};
    image.pixels.reserve(level.pixels.size() * 4);
    for (Pixel pixel : level.pixels) {
        if (use == TextureUse::Color) {
            for (int i = 0; i < 3; ++i)
                pixel[i] = fromLight(pixel[i]);
        } else if (use == TextureUse::NormalMap) {
            for (int i = 0; i < 3; ++i)
                pixel[i] = pixel[i] * 0.5f + 0.5f;
        }
        for (const float value : pixel)
            image.pixels.push_back(toByte(value));
    }
    return image;
}

// The pixels of the old size that one pixel of the new size covers, and how much of each.
struct Covered
{
    std::uint32_t first = 0;
    std::vector<float> parts;
};

std::vector<Covered> coverSide(std::uint64_t oldSize, std::uint64_t newSize)
{
    std::vector<Covered> result(newSize);
    for (std::uint64_t i = 0; i < newSize; ++i) {
        // Whole numbers, so that no pixel is missed or counted twice: the side is oldSize * newSize.
        const std::uint64_t start = i * oldSize;
        const std::uint64_t end = start + oldSize;
        result[i].first = std::uint32_t(start / newSize);
        for (std::uint64_t old = start / newSize; old * newSize < end; ++old) {
            const std::uint64_t part =
                    std::min((old + 1) * newSize, end) - std::max(old * newSize, start);
            result[i].parts.push_back(float(part) / float(oldSize));
        }
    }
    return result;
}

Pixel average(const Level &level, const Covered &columns, const Covered &rows, TextureUse use)
{
    Pixel sum{};
    Pixel solidSum{}; // weighed by how solid each pixel is
    for (std::size_t r = 0; r < rows.parts.size(); ++r) {
        const std::size_t row = (rows.first + r) * std::size_t(level.width);
        for (std::size_t c = 0; c < columns.parts.size(); ++c) {
            const Pixel &pixel = level.pixels[row + columns.first + c];
            const float part = rows.parts[r] * columns.parts[c];
            for (int i = 0; i < 4; ++i) {
                sum[i] += pixel[i] * part;
                solidSum[i] += pixel[i] * part * pixel[3];
            }
        }
    }

    if (use == TextureUse::Color && sum[3] > 0) {
        for (int i = 0; i < 3; ++i)
            sum[i] = solidSum[i] / sum[3];
    } else if (use == TextureUse::NormalMap) {
        const float length = std::hypot(sum[0], sum[1], sum[2]);
        if (length > 0.001f) {
            for (int i = 0; i < 3; ++i)
                sum[i] /= length;
        } else {
            sum = {0, 0, 1, 1}; // opposite directions cancelled out
        }
    }
    return sum;
}

Level resize(const Level &level, std::uint32_t width, std::uint32_t height, TextureUse use)
{
    const auto columns = coverSide(level.width, width);
    const auto rows = coverSide(level.height, height);
    Level result{width, height, {}};
    result.pixels.reserve(std::size_t(width) * height);
    for (const Covered &row : rows) {
        for (const Covered &column : columns)
            result.pixels.push_back(average(level, column, row, use));
    }
    return result;
}

double solidShare(const Level &level, float cutoff)
{
    const auto solid = std::ranges::count_if(
            level.pixels, [cutoff](const Pixel &pixel) { return pixel[3] >= cutoff; });
    return double(solid) / double(level.pixels.size());
}

// Moves each alpha a little towards its neighbours'. Most textures with holes are either solid or
// empty, so many pixels of their smaller versions have the same alpha. This tells them apart.
Level softenAlpha(const Level &level)
{
    Level result = level;
    const auto around = [](std::uint32_t place, std::uint32_t size) {
        return std::array{place > 0 ? place - 1 : size - 1, place, (place + 1) % size};
    };
    for (std::uint32_t y = 0; y < level.height; ++y) {
        for (std::uint32_t x = 0; x < level.width; ++x) {
            float sum = 0;
            for (const std::size_t row : around(y, level.height)) {
                for (const std::uint32_t column : around(x, level.width))
                    sum += level.pixels[row * level.width + column][3];
            }
            float &alpha = result.pixels[std::size_t(y) * level.width + x][3];
            alpha = alpha * 0.75f + sum / 9 * 0.25f;
        }
    }
    return result;
}

// What to multiply the alpha by, so that the given share of the pixels reaches the cutoff.
float findAlphaScale(const Level &level, float cutoff, double share)
{
    std::vector<float> alphas;
    alphas.reserve(level.pixels.size());
    for (const Pixel &pixel : level.pixels)
        alphas.push_back(pixel[3]);
    std::ranges::sort(alphas, std::greater());

    // Pixels with the same alpha are solid together or not at all, whichever comes closer.
    const double wanted = share * double(alphas.size());
    const std::size_t index = std::min(std::size_t(wanted), alphas.size() - 1);
    const auto same = std::ranges::equal_range(alphas, alphas[index], std::greater());
    const double before = double(same.begin() - alphas.begin());
    const double after = double(same.end() - alphas.begin());
    const float lowest = after - wanted <= wanted - before ? alphas[index]
            : before > 0 ? *(same.begin() - 1)
                         : 0;
    if (lowest > 0)
        return cutoff / lowest;
    // None of them, so the most solid pixel has to stay just below the cutoff.
    return alphas.front() < cutoff ? 1 : (cutoff - 1.0f / 255) / alphas.front();
}

} // namespace

std::vector<TextureImage> makeMipmaps(const TextureImage &image, TextureUse use,
                                      std::uint8_t cutoff)
{
    if (image.width == 0 || image.height == 0 || image.width > LargestSide
        || image.height > LargestSide
        || image.pixels.size() != std::size_t(image.width) * image.height * 4)
        return {};

    const float solidFrom = float(cutoff) / 255;
    const bool hasHoles = use == TextureUse::Color && cutoff > 0;
    Level level = readImage(image, use);
    const double share = hasHoles ? solidShare(level, solidFrom) : 1;
    const auto write = [&] {
        if (!hasHoles)
            return writeImage(level, use);
        Level holed = softenAlpha(level);
        const float scale = findAlphaScale(holed, solidFrom, share);
        // Compression changes the alpha a little, so nothing may stay too close to the cutoff.
        constexpr float Spread = 4;
        for (Pixel &pixel : holed.pixels)
            pixel[3] = solidFrom + (pixel[3] * scale - solidFrom) * Spread;
        return writeImage(holed, use);
    };

    std::vector<TextureImage> levels;
    const std::uint32_t width = (image.width + BlockSide - 1) / BlockSide * BlockSide;
    const std::uint32_t height = (image.height + BlockSide - 1) / BlockSide * BlockSide;
    if (width == image.width && height == image.height) {
        // Colours change into the working space; the rest stays exactly as it was.
        levels.push_back(use == TextureUse::Color ? writeImage(level, use) : image);
    } else {
        level = resize(level, width, height, use);
        levels.push_back(write());
    }
    while (level.width > 1 || level.height > 1) {
        level = resize(level, std::max(1u, level.width / 2), std::max(1u, level.height / 2), use);
        levels.push_back(write());
    }
    return levels;
}

} // namespace neweden

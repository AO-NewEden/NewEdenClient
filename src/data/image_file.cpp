// SPDX-License-Identifier: GPL-3.0-only
// How the original's images are hidden comes from Modern Anarchy Online (see THIRD-PARTY-NOTICES.md).
#include "image_file.h"

#include "little_endian.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cstring>
#include <memory>
#include <vector>

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_NO_STDIO
#define STBI_ONLY_BMP
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_MAX_DIMENSIONS 16384 // the most that graphics cards can use
#include <stb_image.h>

namespace neweden {

namespace {

constexpr std::array PngMark{std::byte{0x89}, std::byte{'P'}, std::byte{'N'}, std::byte{'G'}};
constexpr std::array JpegMark{std::byte{0xff}, std::byte{0xd8}, std::byte{0xff}, std::byte{0xe0}};
constexpr std::uint32_t HiddenMarks = 16; // numbers below this stand for a mark: even PNG, odd JPEG

struct FreeImage
{
    void operator()(stbi_uc *pixels) const { stbi_image_free(pixels); }
};

} // namespace

std::optional<TextureImage> readImage(std::span<const std::byte> file, std::string &error)
{
    if (file.size() < PngMark.size() || file.size() > INT_MAX) {
        error = "it has no image";
        return std::nullopt;
    }

    std::vector<std::byte> restored;
    const std::uint32_t mark = little32(file, 0);
    if (mark < HiddenMarks) {
        restored.assign(file.begin(), file.end());
        std::ranges::copy(mark % 2 == 0 ? PngMark : JpegMark, restored.begin());
        file = restored;
    }

    int width = 0;
    int height = 0;
    int channels = 0;
    const std::unique_ptr<stbi_uc, FreeImage> pixels(
            stbi_load_from_memory(reinterpret_cast<const stbi_uc *>(file.data()), int(file.size()),
                                  &width, &height, &channels, STBI_rgb_alpha));
    if (!pixels) {
        error = std::string("its image can't be read: ") + stbi_failure_reason();
        return std::nullopt;
    }
    TextureImage image{std::uint32_t(width), std::uint32_t(height), {}};
    image.pixels.resize(std::size_t(image.width) * image.height * 4);
    std::memcpy(image.pixels.data(), pixels.get(), image.pixels.size());
    return image;
}

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#include "dds_image.h"

#include "dds_file.h"
#include "mipmaps.h"

#include <cstdint>
#include <cstring>

namespace neweden {

godot::Ref<godot::Image> openDds(std::span<const std::byte> file)
{
    godot::PackedByteArray bytes;
    bytes.resize(std::int64_t(file.size()));
    std::memcpy(bytes.ptrw(), file.data(), file.size());
    godot::Ref<godot::Image> image;
    image.instantiate();
    if (image->load_dds_from_buffer(bytes) != godot::OK)
        return {};
    return image;
}

godot::Ref<godot::Image> createPinkImage(godot::Vector2i size)
{
    TextureImage pink{std::uint32_t(size.x), std::uint32_t(size.y), {}};
    for (std::int64_t i = 0; i < std::int64_t(size.x) * size.y; ++i) {
        for (const int value : {255, 0, 255, 255})
            pink.pixels.push_back(std::byte(value));
    }
    return openDds(makeDds(makeMipmaps(pink, TextureUse::Color), TextureUse::Color));
}

} // namespace neweden

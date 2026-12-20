// SPDX-License-Identifier: GPL-3.0-only
#include "original_texture.h"

#include "image_file.h"
#include "playfield_ground.h"
#include "resource_database.h"

namespace neweden {

namespace {

constexpr std::size_t RecordHeaderSize = 12; // type, id, version

} // namespace

std::optional<std::span<const std::byte>> findTextureImage(std::uint32_t type,
                                                           std::span<const std::byte> record,
                                                           std::string &error)
{
    if (type == RecordType::GroundTexture)
        return findGroundImage(record, error);
    if (record.size() <= RecordHeaderSize) {
        error = "it has no image";
        return std::nullopt;
    }
    return record.subspan(RecordHeaderSize);
}

std::optional<TextureImage> readTextureImage(std::uint32_t type, std::span<const std::byte> file,
                                             std::string &error)
{
    auto image = readImage(file, error);
    if (image && type == RecordType::GroundTexture) {
        for (std::size_t i = 3; i < image->pixels.size(); i += 4)
            image->pixels[i] = std::byte(255);
    }
    return image;
}

std::vector<std::byte> loadOriginalTexture(const ResourceDatabase &database,
                                           const TextureCache &cache, std::uint32_t type,
                                           std::uint32_t id, std::string &error)
{
    const auto record = database.read(type, id, error);
    if (!record)
        return {};
    const auto file = findTextureImage(type, *record, error);
    if (!file)
        return {};
    const auto decode = [type, &file](std::string &reason) {
        return readTextureImage(type, *file, reason);
    };
    return cache.load({type, id}, *file, decode, error);
}

} // namespace neweden

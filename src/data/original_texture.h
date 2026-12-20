// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "texture_cache.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace neweden {

class ResourceDatabase;

// The image file inside one of the original game's texture records. It's part of the record, so keep
// that. Returns nothing and sets error if there is none.
std::optional<std::span<const std::byte>> findTextureImage(std::uint32_t type,
                                                           std::span<const std::byte> record,
                                                           std::string &error);

// Unpacks that file. The ground is never transparent, whatever its textures say.
std::optional<TextureImage> readTextureImage(std::uint32_t type, std::span<const std::byte> file,
                                             std::string &error);

// Loads one of the original game's textures through the cache, as it is. Returns what
// TextureCache::load() does. Safe to call from several threads.
std::vector<std::byte> loadOriginalTexture(const ResourceDatabase &database,
                                           const TextureCache &cache, std::uint32_t type,
                                           std::uint32_t id, std::string &error);

} // namespace neweden

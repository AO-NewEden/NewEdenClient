// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "background_work.h"
#include "texture_cache.h"

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/texture2d.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace neweden {

class ResourceDatabase;

// Loads the textures of placed objects in the background, converting those that aren't ready yet.
class ObjectTextures
{
public:
    // Ids are of ObjectTexture records. Starts at once.
    ObjectTextures(std::shared_ptr<const ResourceDatabase> database, TextureCache cache,
                   std::vector<std::uint32_t> ids);

    std::size_t count() const { return m_work.count(); }
    std::size_t done() const { return m_work.done(); }
    bool isFinished() const { return m_work.isFinished(); }

    // Each id's texture. Only once it's finished, and on the main thread. Textures that can't be used
    // are pink.
    std::unordered_map<std::uint32_t, godot::Ref<godot::Texture2D>> textures() const;

private:
    struct Loaded
    {
        godot::Ref<godot::Image> image; // null if it can't be used
        std::string problem; // why, or why it can't be kept in the cache
    };

    const std::shared_ptr<const ResourceDatabase> m_database;
    const TextureCache m_cache;
    const std::vector<std::uint32_t> m_ids;
    std::vector<Loaded> m_loaded;
    BackgroundWork m_work; // last, because it uses all the others
};

} // namespace neweden

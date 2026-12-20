// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "background_work.h"
#include "texture_cache.h"

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/texture2d_array.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace neweden {

class ResourceDatabase;

// Loads a playfield's ground textures in the background, converting those that aren't in the cache.
class GroundTiles
{
public:
    // Ids are of GroundTexture records. Starts at once.
    GroundTiles(std::shared_ptr<const ResourceDatabase> database, TextureCache cache,
                std::vector<std::uint16_t> ids);

    std::size_t count() const { return m_work.count(); }
    std::size_t done() const { return m_work.done(); }
    bool isFinished() const { return m_work.isFinished(); }

    // One layer for each id. Only once it's finished, and on the main thread. Tiles that can't be
    // used are pink. Returns null and sets error if none can.
    godot::Ref<godot::Texture2DArray> texture(std::string &error) const;

private:
    struct Tile
    {
        godot::Ref<godot::Image> image; // null if it can't be used
        std::string problem; // why, or why it can't be kept in the cache
    };

    const std::shared_ptr<const ResourceDatabase> m_database;
    const TextureCache m_cache;
    const std::vector<std::uint16_t> m_ids;
    std::vector<Tile> m_tiles;
    BackgroundWork m_work; // last, because it uses all the others
};

} // namespace neweden

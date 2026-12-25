// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "background_work.h"
#include "texture_cache.h"

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/texture2d_array.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace neweden {

class ResourceDatabase;

// A playfield's ground textures, ready to draw. All layers of a texture array have to have the same
// size, so there is one array for each size.
struct GroundTextures
{
    static constexpr std::size_t MaxArrays = 4; // as in ground.gdshader

    struct Place
    {
        std::uint8_t array = 0;
        std::uint16_t layer = 0;
    };

    std::vector<godot::Ref<godot::Texture2DArray>> arrays;
    std::vector<std::vector<godot::Ref<godot::Image>>> layers; // what each of them was made of
    std::vector<Place> places; // of each tile
};

// Loads a playfield's ground textures in the background, converting those that aren't ready yet.
class GroundTiles
{
public:
    // Ids are of GroundTexture records. Starts at once.
    GroundTiles(std::shared_ptr<const ResourceDatabase> database, TextureCache cache,
                std::vector<std::uint16_t> ids);

    std::size_t count() const { return m_work.count(); }
    std::size_t done() const { return m_work.done(); }
    bool isFinished() const { return m_work.isFinished(); }

    // With a place for each id. Only once it's finished, and on the main thread. Tiles that can't be
    // used are pink. Returns nothing and sets error if none can.
    std::optional<GroundTextures> textures(std::string &error) const;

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

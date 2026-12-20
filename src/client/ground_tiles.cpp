// SPDX-License-Identifier: GPL-3.0-only
#include "ground_tiles.h"

#include "dds_file.h"
#include "original_texture.h"
#include "playfield_ground.h"
#include "resource_database.h"

#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cstring>
#include <limits>
#include <span>
#include <utility>

namespace neweden {

namespace {

using ImageRef = godot::Ref<godot::Image>;

// Null if Godot can't read it.
ImageRef openDds(std::span<const std::byte> file)
{
    godot::PackedByteArray bytes;
    bytes.resize(std::int64_t(file.size()));
    std::memcpy(bytes.ptrw(), file.data(), file.size());
    ImageRef image;
    image.instantiate();
    if (image->load_dds_from_buffer(bytes) != godot::OK)
        return {};
    return image;
}

// Returns null and sets error if the tile can't be used. If it only can't be kept in the cache,
// error is set too. Called from several threads at once.
ImageRef loadTile(const ResourceDatabase &database, const TextureCache &cache, std::uint32_t id,
                  std::string &error)
{
    const auto file =
            loadOriginalTexture(database, cache, RecordType::GroundTexture, id, error);
    if (file.empty())
        return {};
    const auto image = openDds(file);
    if (image.is_null())
        error = "Godot can't read its converted image";
    return image;
}

// Stands in for tiles that can't be used. Easy to spot.
ImageRef createPinkTile(godot::Vector2i size)
{
    TextureImage tile{std::uint32_t(size.x), std::uint32_t(size.y), {}};
    for (std::int64_t i = 0; i < std::int64_t(size.x) * size.y; ++i) {
        for (const int value : {255, 0, 255, 255})
            tile.pixels.push_back(std::byte(value));
    }
    return openDds(makeDds(makeMipmaps(tile, TextureUse::Color), TextureUse::Color));
}

bool fitTogether(const ImageRef &a, const ImageRef &b)
{
    return a->get_size() == b->get_size() && a->get_format() == b->get_format()
            && a->get_mipmap_count() == b->get_mipmap_count();
}

std::size_t mostLayers()
{
    std::size_t most = std::numeric_limits<std::uint16_t>::max();
    if (auto *device = godot::RenderingServer::get_singleton()->get_rendering_device())
        most = std::min(most, std::size_t(device->limit_get(
                                      godot::RenderingDevice::LIMIT_MAX_TEXTURE_ARRAY_LAYERS)));
    return most;
}

void warn(const godot::String &text, const std::string &reason)
{
    godot::UtilityFunctions::push_warning(text + godot::String::utf8(reason.c_str()));
}

} // namespace

GroundTiles::GroundTiles(std::shared_ptr<const ResourceDatabase> database, TextureCache cache,
                         std::vector<std::uint16_t> ids)
    : m_database(std::move(database))
    , m_cache(std::move(cache))
    , m_ids(std::move(ids))
    , m_tiles(m_ids.size())
    , m_work(m_ids.size(), [this](std::size_t i) {
        m_tiles[i].image = loadTile(*m_database, m_cache, m_ids[i], m_tiles[i].problem);
    })
{
}

std::optional<GroundTextures> GroundTiles::textures(std::string &error) const
{
    std::string notKept; // why, for the last tile that couldn't be
    std::vector<std::vector<ImageRef>> groups; // the layers of each array
    std::vector<std::size_t> unusable;
    GroundTextures result;
    result.places.resize(m_tiles.size());

    const auto place = [&](std::size_t i, const ImageRef &image) {
        auto group = std::ranges::find_if(groups, [&image](const std::vector<ImageRef> &layers) {
            return fitTogether(layers.front(), image);
        });
        if (group == groups.end()) {
            if (groups.size() == GroundTextures::MaxArrays)
                return false;
            group = groups.emplace(groups.end());
        }
        result.places[i] = {std::uint8_t(group - groups.begin()), std::uint16_t(group->size())};
        group->push_back(image);
        return true;
    };

    for (std::size_t i = 0; i < m_tiles.size(); ++i) {
        const Tile &tile = m_tiles[i];
        const godot::String name = godot::vformat("Ground texture %d can't be used: ", m_ids[i]);
        if (tile.image.is_null()) {
            warn(name, tile.problem);
            unusable.push_back(i);
        } else if (!place(i, tile.image)) {
            warn(name, "the playfield's tiles have too many different sizes");
            unusable.push_back(i);
        } else if (!tile.problem.empty()) {
            notKept = tile.problem;
        }
    }
    if (groups.empty()) {
        error = "none of its ground textures can be used";
        return std::nullopt;
    }
    if (!unusable.empty()) {
        const ImageRef pink = createPinkTile(groups.front().front()->get_size());
        for (const std::size_t i : unusable) {
            result.places[i] = {0, std::uint16_t(groups.front().size())};
            groups.front().push_back(pink);
        }
    }
    // Once is enough: a full disk affects every tile.
    if (!notKept.empty())
        warn("Converted ground textures can't be kept, so they will be converted again next time: ",
             notKept);

    for (const std::vector<ImageRef> &images : groups) {
        if (images.size() > mostLayers()) {
            error = "the graphics card can't hold this many ground tiles";
            return std::nullopt;
        }
        godot::TypedArray<ImageRef> layers;
        for (const ImageRef &image : images)
            layers.push_back(image);
        godot::Ref<godot::Texture2DArray> array;
        array.instantiate();
        if (array->create_from_images(layers) != godot::OK) {
            error = "the graphics card refused the ground textures";
            return std::nullopt;
        }
        result.arrays.push_back(array);
    }
    return result;
}

} // namespace neweden

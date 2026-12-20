// SPDX-License-Identifier: GPL-3.0-only
#include "ground_tiles.h"

#include "dds_file.h"
#include "playfield_ground.h"
#include "resource_database.h"

#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <cstring>
#include <optional>
#include <span>
#include <utility>

namespace neweden {

namespace {

// Every tile in a texture array has to have the same size. The original's all have this one, apart
// from a few smaller ones.
constexpr std::uint32_t TileSide = 256; // in pixels

godot::PackedByteArray toGodot(std::span<const std::byte> bytes)
{
    godot::PackedByteArray result;
    result.resize(std::int64_t(bytes.size()));
    std::memcpy(result.ptrw(), bytes.data(), bytes.size());
    return result;
}

std::optional<TextureImage> unpackTile(const GroundImage &source, std::string &error)
{
    godot::Ref<godot::Image> image;
    image.instantiate();
    const godot::PackedByteArray bytes = toGodot(source.file);
    const godot::Error result = source.format == GroundImage::Format::Png
            ? image->load_png_from_buffer(bytes)
            : image->load_jpg_from_buffer(bytes);
    if (result != godot::OK || image->is_empty()) {
        error = "its image is damaged";
        return {};
    }
    image->convert(godot::Image::FORMAT_RGB8); // the ground is never transparent
    image->convert(godot::Image::FORMAT_RGBA8);
    if (image->get_size() != godot::Vector2i(TileSide, TileSide))
        image->resize(TileSide, TileSide, godot::Image::INTERPOLATE_CUBIC);

    const godot::PackedByteArray pixels = image->get_data();
    TextureImage tile{TileSide, TileSide, std::vector<std::byte>(std::size_t(pixels.size()))};
    std::memcpy(tile.pixels.data(), pixels.ptr(), tile.pixels.size());
    return tile;
}

// Null if Godot can't read it.
godot::Ref<godot::Image> openDds(std::span<const std::byte> file)
{
    godot::Ref<godot::Image> image;
    image.instantiate();
    if (image->load_dds_from_buffer(toGodot(file)) != godot::OK)
        return {};
    return image;
}

// Returns null and sets error if the tile can't be used. If it only can't be kept in the cache,
// error is set too. Called from several threads at once.
godot::Ref<godot::Image> loadTile(const ResourceDatabase &database, const TextureCache &cache,
                                  std::uint32_t id, std::string &error)
{
    const auto record = database.read(RecordType::GroundTexture, id, error);
    if (!record)
        return {};
    const auto source = findGroundImage(*record, error);
    if (!source)
        return {};

    const auto decode = [&source](std::string &reason) { return unpackTile(*source, reason); };
    const auto file = cache.load({RecordType::GroundTexture, id}, source->file, decode, error);
    if (file.empty())
        return {};
    const auto image = openDds(file);
    if (image.is_null())
        error = "Godot can't read its converted image";
    return image;
}

// Stands in for tiles that can't be used. Easy to spot.
godot::Ref<godot::Image> createPinkTile()
{
    TextureImage tile{TileSide, TileSide, {}};
    for (std::uint32_t i = 0; i < TileSide * TileSide; ++i) {
        for (const int value : {255, 0, 255, 255})
            tile.pixels.push_back(std::byte(value));
    }
    return openDds(makeDds(makeMipmaps(tile, TextureUse::Color), TextureUse::Color));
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

godot::Ref<godot::Texture2DArray> GroundTiles::texture(std::string &error) const
{
    auto *device = godot::RenderingServer::get_singleton()->get_rendering_device();
    if (device && m_tiles.size() > device->limit_get(
                          godot::RenderingDevice::LIMIT_MAX_TEXTURE_ARRAY_LAYERS)) {
        error = "the graphics card can't hold this many ground tiles";
        return {};
    }

    godot::TypedArray<godot::Ref<godot::Image>> layers;
    std::size_t unusable = 0;
    std::string notKept; // why, for the last tile that couldn't be
    godot::Ref<godot::Image> pink;
    for (std::size_t i = 0; i < m_tiles.size(); ++i) {
        const Tile &tile = m_tiles[i];
        if (tile.image.is_null()) {
            godot::UtilityFunctions::push_warning(
                    godot::vformat("Ground texture %d can't be used: %s", m_ids[i],
                                   godot::String::utf8(tile.problem.c_str())));
            ++unusable;
            if (pink.is_null())
                pink = createPinkTile();
        } else if (!tile.problem.empty()) {
            notKept = tile.problem;
        }
        layers.push_back(tile.image.is_null() ? pink : tile.image);
    }
    if (unusable == m_tiles.size()) {
        error = "none of its ground textures can be used";
        return {};
    }
    // Once is enough: a full disk affects every tile.
    if (!notKept.empty())
        godot::UtilityFunctions::push_warning(
                godot::vformat("Converted ground textures can't be kept, so they will be converted "
                               "again next time: %s", godot::String::utf8(notKept.c_str())));

    godot::Ref<godot::Texture2DArray> texture;
    texture.instantiate();
    if (texture->create_from_images(layers) != godot::OK) {
        error = "the graphics card refused the ground textures";
        return {};
    }
    return texture;
}

} // namespace neweden

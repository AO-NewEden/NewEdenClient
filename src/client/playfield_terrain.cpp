// SPDX-License-Identifier: GPL-3.0-only
#include "playfield_terrain.h"

#include "dds_file.h"
#include "resource_database.h"
#include "texture_cache.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cstring>
#include <optional>
#include <span>
#include <utility>

namespace neweden {

namespace {

constexpr std::uint32_t ChunkCells = 64; // along each side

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
// error is set too.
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

void PlayfieldTerrain::_bind_methods()
{
}

bool PlayfieldTerrain::load(const ResourceDatabase &database, const TextureCache &cache,
                            PlayfieldGround ground, std::string &error)
{
    m_ground = std::move(ground);

    const auto tiles = loadTiles(database, cache, error);
    if (tiles.is_null())
        return false;
    const auto material = createMaterial(tiles);
    if (material.is_null()) {
        error = "the ground shader is missing";
        return false;
    }

    while (get_child_count() > 0) {
        godot::Node *child = get_child(0);
        remove_child(child);
        child->queue_free();
    }
    for (std::uint32_t row = 0; row < m_ground.cellsDown; row += ChunkCells) {
        for (std::uint32_t column = 0; column < m_ground.cellsAcross; column += ChunkCells) {
            auto *chunk = memnew(godot::MeshInstance3D);
            chunk->set_mesh(createChunk(column, row));
            chunk->set_material_override(material);
            chunk->set_position({float(column) * m_ground.cellSize, 0,
                                 -float(row) * m_ground.cellSize});
            add_child(chunk);
        }
    }
    return true;
}

godot::Vector3 PlayfieldTerrain::middle() const
{
    if (m_ground.heights.empty())
        return {};
    const std::uint32_t column = m_ground.cellsAcross / 2;
    const std::uint32_t row = m_ground.cellsDown / 2;
    return {float(column) * m_ground.cellSize, heightAt(column, row),
            -float(row) * m_ground.cellSize};
}

float PlayfieldTerrain::heightAt(std::uint32_t column, std::uint32_t row) const
{
    return m_ground.heights[std::size_t(row) * m_ground.gridWidth + column];
}

godot::Vector3 PlayfieldTerrain::normalAt(std::uint32_t column, std::uint32_t row) const
{
    const std::uint32_t west = column > 0 ? column - 1 : column;
    const std::uint32_t east = std::min(column + 1, m_ground.cellsAcross);
    const std::uint32_t south = row > 0 ? row - 1 : row;
    const std::uint32_t north = std::min(row + 1, m_ground.cellsDown);

    const float slopeEast = (heightAt(east, row) - heightAt(west, row))
            / (float(east - west) * m_ground.cellSize);
    const float slopeNorth = (heightAt(column, north) - heightAt(column, south))
            / (float(north - south) * m_ground.cellSize);
    return godot::Vector3(-slopeEast, 1, slopeNorth).normalized();
}

godot::Ref<godot::Texture2DArray> PlayfieldTerrain::loadTiles(const ResourceDatabase &database,
                                                              const TextureCache &cache,
                                                              std::string &error) const
{
    const std::size_t count = m_ground.tileTextures.size();
    const auto *device = godot::RenderingServer::get_singleton()->get_rendering_device();
    if (device) {
        const std::uint64_t limit = const_cast<godot::RenderingDevice *>(device)->limit_get(
                godot::RenderingDevice::LIMIT_MAX_TEXTURE_ARRAY_LAYERS);
        if (count > limit) {
            error = "the graphics card can't hold this many ground tiles";
            return {};
        }
    }

    godot::TypedArray<godot::Ref<godot::Image>> layers;
    std::size_t unusable = 0;
    std::string notKept; // why, for the last tile that couldn't be
    for (const std::uint16_t id : m_ground.tileTextures) {
        std::string reason;
        godot::Ref<godot::Image> image = loadTile(database, cache, id, reason);
        if (image.is_null()) {
            godot::UtilityFunctions::push_warning(
                    godot::vformat("Ground texture %d can't be used: %s", id,
                                   godot::String::utf8(reason.c_str())));
            ++unusable;
            image = createPinkTile();
        } else if (!reason.empty()) {
            notKept = reason;
        }
        layers.push_back(image);
    }
    if (unusable == count) {
        error = "none of its ground textures can be used";
        return {};
    }
    // Once is enough: a full disk affects every tile.
    if (!notKept.empty())
        godot::UtilityFunctions::push_warning(
                godot::vformat("Converted ground textures can't be kept, so they will be converted "
                               "again next time: %s", godot::String::utf8(notKept.c_str())));

    godot::Ref<godot::Texture2DArray> tiles;
    tiles.instantiate();
    if (tiles->create_from_images(layers) != godot::OK) {
        error = "the graphics card refused the ground textures";
        return {};
    }
    return tiles;
}

godot::Ref<godot::Material> PlayfieldTerrain::createMaterial(
        const godot::Ref<godot::Texture2DArray> &tiles) const
{
    const godot::Ref<godot::Shader> shader =
            godot::ResourceLoader::get_singleton()->load("res://ground.gdshader");
    if (shader.is_null())
        return {};

    godot::PackedByteArray bytes;
    bytes.resize(std::int64_t(m_ground.tiles.size() * 2));
    std::uint8_t *target = bytes.ptrw();
    for (const std::uint16_t tile : m_ground.tiles) {
        *target++ = std::uint8_t(tile);
        *target++ = std::uint8_t(tile >> 8);
    }
    const auto cells = godot::Image::create_from_data(
            std::int32_t(m_ground.gridWidth - 1), std::int32_t(m_ground.gridHeight - 1), false,
            godot::Image::FORMAT_RG8, bytes);

    godot::Ref<godot::ShaderMaterial> material;
    material.instantiate();
    material->set_shader(shader);
    material->set_shader_parameter("cells", godot::ImageTexture::create_from_image(cells));
    material->set_shader_parameter("tile_images", tiles);
    return material;
}

godot::Ref<godot::Mesh> PlayfieldTerrain::createChunk(std::uint32_t firstColumn,
                                                      std::uint32_t firstRow) const
{
    const std::uint32_t across = std::min(ChunkCells, m_ground.cellsAcross - firstColumn);
    const std::uint32_t down = std::min(ChunkCells, m_ground.cellsDown - firstRow);
    const std::uint32_t side = across + 1;

    godot::PackedVector3Array positions;
    godot::PackedVector3Array normals;
    godot::PackedVector2Array cells;
    godot::PackedInt32Array corners;
    positions.resize(side * (down + 1));
    normals.resize(positions.size());
    cells.resize(positions.size());
    corners.resize(std::int64_t(across) * down * 6);

    godot::Vector3 *position = positions.ptrw();
    godot::Vector3 *normal = normals.ptrw();
    godot::Vector2 *cell = cells.ptrw();
    for (std::uint32_t r = 0; r <= down; ++r) {
        for (std::uint32_t c = 0; c <= across; ++c) {
            const std::uint32_t column = firstColumn + c;
            const std::uint32_t row = firstRow + r;
            *position++ = {float(c) * m_ground.cellSize, heightAt(column, row),
                           -float(r) * m_ground.cellSize};
            *normal++ = normalAt(column, row);
            *cell++ = {float(column), float(row)};
        }
    }

    // The original game splits every cell from its south-east to its north-west corner. Players
    // stand on these triangles, so they can't be split another way.
    std::int32_t *corner = corners.ptrw();
    for (std::uint32_t r = 0; r < down; ++r) {
        for (std::uint32_t c = 0; c < across; ++c) {
            const auto southWest = std::int32_t(r * side + c);
            const std::int32_t southEast = southWest + 1;
            const std::int32_t northWest = southWest + std::int32_t(side);
            const std::int32_t northEast = northWest + 1;
            for (const std::int32_t index :
                 {southWest, northWest, southEast, southEast, northWest, northEast})
                *corner++ = index;
        }
    }

    godot::Array arrays;
    arrays.resize(godot::Mesh::ARRAY_MAX);
    arrays[godot::Mesh::ARRAY_VERTEX] = positions;
    arrays[godot::Mesh::ARRAY_NORMAL] = normals;
    arrays[godot::Mesh::ARRAY_TEX_UV] = cells;
    arrays[godot::Mesh::ARRAY_INDEX] = corners;

    godot::Ref<godot::ArrayMesh> mesh;
    mesh.instantiate();
    mesh->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays);
    return mesh;
}

} // namespace neweden

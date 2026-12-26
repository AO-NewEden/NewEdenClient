// SPDX-License-Identifier: GPL-3.0-only
#include "playfield_terrain.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>

#include <algorithm>
#include <utility>

namespace neweden {

namespace {

constexpr std::uint32_t ChunkCells = 64; // along each side

} // namespace

void PlayfieldTerrain::_bind_methods()
{
}

bool PlayfieldTerrain::load(PlayfieldGround ground, const GroundTextures &textures,
                            std::string &error)
{
    m_ground = std::move(ground);

    const auto material = createMaterial(textures);
    m_material = material;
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

void PlayfieldTerrain::use(PlayfieldGround ground,
                           const godot::Ref<godot::ShaderMaterial> &material)
{
    m_ground = std::move(ground);
    m_material = material;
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

godot::Ref<godot::Texture2D> createSnowTexture(const SnowFreeMap &snow)
{
    if (snow.snow.empty())
        return {};
    godot::PackedByteArray bytes;
    bytes.resize(std::int64_t(snow.snow.size()));
    std::ranges::copy(snow.snow, bytes.ptrw());
    const auto image = godot::Image::create_from_data(std::int32_t(snow.width),
                                                      std::int32_t(snow.height), false,
                                                      godot::Image::FORMAT_R8, bytes);
    return godot::ImageTexture::create_from_image(image);
}

void PlayfieldTerrain::showSnow(const godot::Ref<godot::Texture2D> &snow)
{
    if (m_material.is_null() || snow.is_null())
        return;
    m_material->set_shader_parameter("snow_cover", snow);
    m_material->set_shader_parameter("snow_cell", SnowFreeMap::CellSize);
    m_material->set_shader_parameter("has_snow", true);
    m_material->set_shader_parameter(
            "lava_noise", godot::ResourceLoader::get_singleton()->load("res://wave_noise.tres"));
}

godot::Ref<godot::ShaderMaterial> PlayfieldTerrain::createMaterial(
        const GroundTextures &textures) const
{
    const godot::Ref<godot::Shader> shader =
            godot::ResourceLoader::get_singleton()->load("res://ground.gdshader");
    if (shader.is_null())
        return {};

    godot::PackedByteArray bytes;
    bytes.resize(std::int64_t(m_ground.tiles.size() * 4));
    std::uint8_t *target = bytes.ptrw();
    for (const std::uint16_t tile : m_ground.tiles) {
        const auto place = textures.places[tile & PlayfieldGround::TileMask];
        *target++ = std::uint8_t(place.layer);
        *target++ = std::uint8_t(place.layer >> 8);
        *target++ = place.array;
        *target++ = std::uint8_t(tile >> PlayfieldGround::TurnShift);
    }
    const auto cells = godot::Image::create_from_data(
            std::int32_t(m_ground.gridWidth - 1), std::int32_t(m_ground.gridHeight - 1), false,
            godot::Image::FORMAT_RGBA8, bytes);

    godot::Array arrays;
    for (std::size_t i = 0; i < GroundTextures::MaxArrays; ++i)
        arrays.push_back(textures.arrays[i < textures.arrays.size() ? i : 0]); // all must be set

    godot::Ref<godot::ShaderMaterial> material;
    material.instantiate();
    material->set_shader(shader);
    material->set_shader_parameter("cells", godot::ImageTexture::create_from_image(cells));
    material->set_shader_parameter("tile_images", arrays);

    const std::vector<std::uint8_t> shares = findCooledLava(m_ground);
    if (!shares.empty()) {
        godot::PackedByteArray lava;
        lava.resize(std::int64_t(shares.size()));
        std::ranges::copy(shares, lava.ptrw());
        const auto image = godot::Image::create_from_data(cells->get_width(), cells->get_height(),
                                                          false, godot::Image::FORMAT_R8, lava);
        material->set_shader_parameter("lava_shares", godot::ImageTexture::create_from_image(image));
        material->set_shader_parameter(
                "lava_noise", godot::ResourceLoader::get_singleton()->load("res://wave_noise.tres"));
    }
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

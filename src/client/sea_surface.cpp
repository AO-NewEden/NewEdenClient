// SPDX-License-Identifier: GPL-3.0-only
#include "sea_surface.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/viewport.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <random>
#include <unordered_map>

namespace neweden {

namespace {

// The water's mesh is a square of small cells around the camera, and rings around it whose cells
// double in size each time. Its sizes are counted in the smallest cells.
constexpr float SmallestCell = 0.5f; // metres
constexpr int FineHalf = 128; // half of the square's side
constexpr int Rings = 6;

// The mesh follows the camera in steps of twice the largest cell, so that no vertex slides along.
constexpr float CameraStep = float(2 << Rings) * SmallestCell;

constexpr float WeakestSpray = 0.05f; // sources hit with less strength throw no spray
// Puffs that make up one source's spray: more for a longer stretch of shore, within limits.
constexpr std::size_t PuffsPerShore = 3;
constexpr std::size_t FewestPuffs = 6;
constexpr std::size_t MostPuffs = 16;
constexpr float PuffScatter = 4; // metres, the width of the square they start in around a shore

class SeaMesh
{
public:
    godot::Ref<godot::ArrayMesh> build()
    {
        for (int x = -FineHalf; x < FineHalf; ++x) {
            for (int z = -FineHalf; z < FineHalf; ++z)
                addCell(x, z, 1, 0);
        }
        for (int ring = 1; ring <= Rings; ++ring) {
            const int size = 1 << ring;
            const int hole = FineHalf * size / 2;
            const int half = FineHalf * size;
            for (int x = -half; x < half; x += size) {
                for (int z = -half; z < half; z += size) {
                    if (x < -hole || x >= hole || z < -hole || z >= hole)
                        addCell(x, z, size, hole);
                }
            }
        }

        godot::Array arrays;
        arrays.resize(godot::Mesh::ARRAY_MAX);
        arrays[godot::Mesh::ARRAY_VERTEX] = m_positions;
        arrays[godot::Mesh::ARRAY_INDEX] = m_corners;
        godot::Ref<godot::ArrayMesh> mesh;
        mesh.instantiate();
        mesh->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays);

        // The shader moves the mesh to wherever the water is.
        const float half = float(FineHalf << Rings) * SmallestCell;
        mesh->set_custom_aabb({{-half, -10000, -half}, {half * 2, 20000, half * 2}});
        return mesh;
    }

private:
    std::int32_t vertex(int x, int z)
    {
        const std::int64_t key = std::int64_t(x) * 0x100000 + z;
        const auto [entry, added] = m_vertices.try_emplace(key, std::int32_t(m_vertices.size()));
        if (added)
            m_positions.push_back(godot::Vector3(float(x), 0, float(z)) * SmallestCell);
        return entry->second;
    }

    void addTriangle(std::int32_t a, std::int32_t b, std::int32_t c)
    {
        m_corners.push_back(a);
        m_corners.push_back(b);
        m_corners.push_back(c);
    }

    // Cells are split the same way as the ground's, so that water can lie flat on the sand. A cell
    // beside the hole has two smaller neighbours there, and needs the corner that they share.
    void addCell(int x, int z, int size, int hole)
    {
        const std::int32_t northWest = vertex(x, z);
        const std::int32_t northEast = vertex(x + size, z);
        const std::int32_t southWest = vertex(x, z + size);
        const std::int32_t southEast = vertex(x + size, z + size);
        const bool besideX = z >= -hole && z < hole;
        const bool besideZ = x >= -hole && x < hole;

        const auto addSplit = [&](std::int32_t middle, std::int32_t a, std::int32_t b,
                                  std::int32_t c, std::int32_t d) { // the hole is beyond a and b
            addTriangle(a, middle, d);
            addTriangle(middle, c, d);
            addTriangle(middle, b, c);
        };
        if (hole > 0 && besideX && x + size == -hole) {
            addSplit(vertex(x + size, z + size / 2), northEast, southEast, southWest, northWest);
        } else if (hole > 0 && besideX && x == hole) {
            addSplit(vertex(x, z + size / 2), southWest, northWest, northEast, southEast);
        } else if (hole > 0 && besideZ && z + size == -hole) {
            addSplit(vertex(x + size / 2, z + size), southEast, southWest, northWest, northEast);
        } else if (hole > 0 && besideZ && z == hole) {
            addSplit(vertex(x + size / 2, z), northWest, northEast, southEast, southWest);
        } else {
            addTriangle(southWest, northWest, southEast);
            addTriangle(southEast, northWest, northEast);
        }
    }

    std::unordered_map<std::int64_t, std::int32_t> m_vertices;
    godot::PackedVector3Array m_positions;
    godot::PackedInt32Array m_corners;
};

godot::Ref<godot::Texture2D> createMap(const SeaMap &sea)
{
    static_assert(sizeof(SeaMap::Point) == 4 * sizeof(float));
    godot::PackedByteArray bytes;
    bytes.resize(std::int64_t(sea.points.size() * sizeof(SeaMap::Point)));
    std::memcpy(bytes.ptrw(), sea.points.data(), std::size_t(bytes.size()));
    return godot::ImageTexture::create_from_image(
            godot::Image::create_from_data(std::int32_t(sea.width), std::int32_t(sea.height), false,
                                           godot::Image::FORMAT_RGBAF, bytes));
}

// Half floats are plenty for a few metres.
godot::Ref<godot::Texture2D> createRoom(const SeaMap &sea)
{
    godot::PackedByteArray bytes;
    bytes.resize(std::int64_t(sea.room.size() * sizeof(float)));
    std::memcpy(bytes.ptrw(), sea.room.data(), std::size_t(bytes.size()));
    const godot::Ref<godot::Image> image =
            godot::Image::create_from_data(std::int32_t(sea.roomWidth),
                                           std::int32_t(sea.roomHeight), false,
                                           godot::Image::FORMAT_RF, bytes);
    image->convert(godot::Image::FORMAT_RH);
    return godot::ImageTexture::create_from_image(image);
}

// Every puff's place on the shore, with its source's strength, a random number, and the way to
// its source's middle, which times them all, so that a wave crest throws up one spray there. The
// shader works out where each flies from there.
godot::Ref<godot::MultiMesh> createSpray(const SeaMap &sea)
{
    std::minstd_rand random(1); // always the same spray on the same shore
    const auto next = [&] { return float(random() - random.min()) / float(random.max()); };

    godot::PackedFloat32Array puffs;
    for (const SpraySource &source : findSpraySources(sea, WeakestSpray)) {
        const std::size_t count =
                std::clamp(source.shores.size() * PuffsPerShore, FewestPuffs, MostPuffs);
        for (std::size_t i = 0; i < count; ++i) {
            const SeaMap::Shore &shore = sea.shores[source.shores[i % source.shores.size()]];
            const float x = shore.x + (next() - 0.5f) * PuffScatter;
            const float z = -shore.z + (next() - 0.5f) * PuffScatter; // Godot's z points south
            for (const float value : {1.f, 0.f, 0.f, x, //
                                      0.f, 1.f, 0.f, shore.level, //
                                      0.f, 0.f, 1.f, z, //
                                      source.strength, next(), source.x - x, -source.z - z})
                puffs.push_back(value);
        }
    }
    if (puffs.is_empty())
        return {};

    godot::Ref<godot::QuadMesh> quad;
    quad.instantiate();
    godot::Ref<godot::MultiMesh> spray;
    spray.instantiate();
    spray->set_transform_format(godot::MultiMesh::TRANSFORM_3D);
    spray->set_use_custom_data(true);
    spray->set_mesh(quad);
    spray->set_instance_count(std::int32_t(puffs.size() / 16));
    spray->set_buffer(puffs);
    return spray;
}

} // namespace

void SeaSurface::_bind_methods()
{
}

bool SeaSurface::load(const SeaMap &sea, float cellSize, std::string &error)
{
    m_map.unref();
    if (m_water)
        m_water->set_mesh({});
    if (m_spray)
        m_spray->set_multimesh({});
    if (sea.points.empty())
        return true;

    m_map = createMap(sea);
    const godot::Ref<godot::Texture2D> room = createRoom(sea);
    const auto loadMaterial = [&](const char *path) {
        const godot::Ref<godot::ShaderMaterial> original =
                godot::ResourceLoader::get_singleton()->load(path);
        if (original.is_null()) {
            error = "a material for the sea is missing";
            return original;
        }
        const godot::Ref<godot::ShaderMaterial> material = original->duplicate();
        material->set_shader_parameter("sea_map", m_map);
        material->set_shader_parameter("cell_size", cellSize);
        material->set_shader_parameter("room_map", room);
        material->set_shader_parameter("room_cell", SeaMap::RoomCell);
        return material;
    };
    const auto water = loadMaterial("res://sea.tres");
    const auto spray = loadMaterial("res://spray.tres");
    if (water.is_null() || spray.is_null())
        return false;
    // Always after the water: Godot sorts the two by their middles, and the sea is so large that
    // its far water would otherwise be drawn over spray in front of it.
    spray->set_render_priority(water->get_render_priority() + 1);

    if (!m_water) {
        m_water = memnew(godot::MeshInstance3D);
        m_spray = memnew(godot::MultiMeshInstance3D);
        m_spray->set_cast_shadows_setting(godot::GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
        m_water->set_cast_shadows_setting(godot::GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
        add_child(m_water);
        add_child(m_spray);
    }
    m_water->set_mesh(SeaMesh().build());
    m_water->set_material_override(water);
    m_spray->set_multimesh(createSpray(sea));
    m_spray->set_material_override(spray);
    return true;
}

void SeaSurface::_process(double)
{
    const auto *camera = get_viewport()->get_camera_3d();
    if (!camera || m_map.is_null())
        return;
    const godot::Vector3 eye = camera->get_global_position();
    m_water->set_global_position({std::round(eye.x / CameraStep) * CameraStep, 0,
                                  std::round(eye.z / CameraStep) * CameraStep});
}

} // namespace neweden

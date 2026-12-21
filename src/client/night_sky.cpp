// SPDX-License-Identifier: GPL-3.0-only
#include "night_sky.h"

#include "original_texture.h"
#include "playfield_ground.h"
#include "resource_database.h"

#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/sky.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <cstring>

namespace neweden {

namespace {

constexpr std::uint32_t MapWidth = 4096; // about as sharp as the game's picture on its dome
constexpr std::uint32_t MapHeight = 1160; // down to SkyPainter::Lowest

void warn(const char *what, const std::string &reason)
{
    godot::UtilityFunctions::push_warning(godot::String("The night sky has no ") + what + ": "
                                          + godot::String::utf8(reason.c_str()));
}

std::optional<Model> readSkyModel(const ResourceDatabase &database, std::uint32_t id,
                                  std::string &error)
{
    const auto record = database.read(RecordType::Model, id, error);
    auto model = record ? readModel(*record, error) : std::nullopt;
    if (model && (model->parts.empty() || model->parts[0].material >= model->materials.size()
                  || model->materials[model->parts[0].material].textures.empty())) {
        error = "its model has no picture";
        return std::nullopt;
    }
    return model;
}

std::optional<TextureImage> readPicture(const ResourceDatabase &database, const Model &model,
                                        std::string &error)
{
    const std::uint32_t id = model.materials[model.parts[0].material].textures[0];
    const auto record = database.read(RecordType::ObjectTexture, id, error);
    const auto file = record ? findTextureImage(RecordType::ObjectTexture, *record, error)
                             : std::nullopt;
    return file ? readTextureImage(RecordType::ObjectTexture, *file, error) : std::nullopt;
}

godot::Ref<godot::Texture2D> createTexture(const std::vector<std::byte> &pixels,
                                           std::uint32_t width, std::uint32_t height,
                                           godot::Image::Format format, bool mipmaps)
{
    godot::PackedByteArray bytes;
    bytes.resize(std::int64_t(pixels.size()));
    std::memcpy(bytes.ptrw(), pixels.data(), pixels.size());
    const godot::Ref<godot::Image> image = godot::Image::create_from_data(
            std::int32_t(width), std::int32_t(height), false, format, bytes);
    if (mipmaps)
        image->generate_mipmaps();
    return godot::ImageTexture::create_from_image(image);
}

} // namespace

void NightSky::_bind_methods()
{
}

void NightSky::prepare(const ResourceDatabase &database)
{
    std::string error;
    const auto moon = readSkyModel(database, SkyModel::LargeMoon, error);
    m_moonPicture = moon ? readPicture(database, *moon, error) : std::nullopt;
    if (!m_moonPicture)
        warn("moons", error);
    m_stars = readSkyModel(database, SkyModel::Stars, error);
    m_starPicture = m_stars ? readPicture(database, *m_stars, error) : std::nullopt;
    if (!m_starPicture) {
        warn("stars", error);
        return;
    }
    constexpr std::size_t RowSize = std::size_t(MapWidth) * 3;
    m_painter.emplace(m_stars->parts[0], *m_starPicture, MapWidth, MapHeight);
    m_map.resize(RowSize * MapHeight);
    m_work = std::make_unique<BackgroundWork>(MapHeight, [this](std::size_t row) {
        m_painter->paintRow(std::uint32_t(row),
                            std::span(m_map).subspan(row * RowSize, RowSize));
    });
}

bool NightSky::replaceSky(godot::WorldEnvironment &world)
{
    const godot::Ref<godot::Environment> night =
            godot::ResourceLoader::get_singleton()->load("res://night.tres");
    const godot::Ref<godot::Sky> sky = night.is_valid() ? night->get_sky() : nullptr;
    const godot::Ref<godot::ShaderMaterial> material =
            sky.is_valid() ? sky->get_material() : godot::Ref<godot::Material>();
    if (material.is_null())
        return false;

    // In the order of the arrays in night_sky.gdshader.
    godot::PackedVector3Array directions;
    godot::PackedColorArray colours;
    for (const char *name : {"Large", "Small", "Medium"}) {
        const auto *light = get_node<godot::DirectionalLight3D>(name);
        if (!light)
            return false;
        directions.push_back(light->get_transform().basis.get_column(2));
        colours.push_back(light->get_color());
    }
    material->set_shader_parameter("moon_directions", directions);
    material->set_shader_parameter("moon_colours", colours);
    material->set_shader_parameter("has_moons", m_moonPicture.has_value());
    if (m_moonPicture)
        material->set_shader_parameter(
                "moon_picture", createTexture(m_moonPicture->pixels, m_moonPicture->width,
                                              m_moonPicture->height, godot::Image::FORMAT_RGBA8,
                                              true));
    if (m_work)
        material->set_shader_parameter(
                "stars", createTexture(m_map, MapWidth, MapHeight, godot::Image::FORMAT_RGB8,
                                       false));
    m_work.reset();
    m_map = {};
    world.set_environment(night);
    show();
    return true;
}

} // namespace neweden

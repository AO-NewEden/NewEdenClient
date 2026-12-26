// SPDX-License-Identifier: GPL-3.0-only
#include "sky_pictures.h"

#include "original_texture.h"
#include "packed_bytes.h"
#include "playfield_ground.h"
#include "resource_database.h"

#include <godot_cpp/variant/utility_functions.hpp>

#include <span>
#include <string>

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

} // namespace

SkyPictures::SkyPictures(const ResourceDatabase &database)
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

godot::Ref<godot::Image> SkyPictures::stars() const
{
    if (!m_work)
        return {};
    return godot::Image::create_from_data(std::int32_t(MapWidth), std::int32_t(MapHeight), false,
                                          godot::Image::FORMAT_RGB8, toPacked(m_map));
}

godot::Ref<godot::Image> SkyPictures::moon() const
{
    if (!m_moonPicture)
        return {};
    const godot::Ref<godot::Image> image = godot::Image::create_from_data(
            std::int32_t(m_moonPicture->width), std::int32_t(m_moonPicture->height), false,
            godot::Image::FORMAT_RGBA8, toPacked(m_moonPicture->pixels));
    image->generate_mipmaps();
    return image;
}

} // namespace neweden

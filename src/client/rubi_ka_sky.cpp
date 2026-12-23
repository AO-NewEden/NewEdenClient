// SPDX-License-Identifier: GPL-3.0-only
#include "rubi_ka_sky.h"

#include "biome.h"
#include "godot_colour.h"
#include "original_texture.h"
#include "playfield_ground.h"
#include "resource_database.h"
#include "sky_motion.h"

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/sky.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace neweden {

namespace {

constexpr std::uint32_t MapWidth = 4096; // about as sharp as the game's picture on its dome
constexpr std::uint32_t MapHeight = 1160; // down to SkyPainter::Lowest
constexpr std::uint32_t CloudMapSize = 2048; // clouds are soft, so this is sharp enough

constexpr double UpdateStep = 1; // seconds of the shown time, in which a sun moves about half a pixel
constexpr float NightLight = 0.05f; // of the light by day
constexpr float SmallSunStrength = 0.5f; // of the large sun's light

const godot::Color SandColour(0.76f, 0.55f, 0.36f); // in the air, in full daylight
constexpr float ThickestSand = 0.028f; // the fog's density: little is left after a hundred metres

// What each kind of aurora makes of the night's light on the ground.
const std::array<godot::Color, AuroraKinds> AuroraGlow{{{0.14f, 0.42f, 0.32f},
                                                        {0.14f, 0.42f, 0.27f},
                                                        {0.42f, 0.24f, 0.36f},
                                                        {0.3f, 0.25f, 0.5f},
                                                        {0.42f, 0.2f, 0.26f}}};

constexpr float CycleSeconds = 20; // for each kind, when they are shown one after the other

// Its waves move in real time, however fast the sky does. They repeat after an hour.
float auroraSeconds()
{
    return float(double(godot::Time::get_singleton()->get_ticks_msec() % 3600000) / 1000);
}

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

// The game's z points north; Godot's points south.
godot::Vector3 toGodot(const std::array<float, 3> &v)
{
    return {v[0], v[1], -v[2]};
}

float degreesUp(const std::array<float, 3> &direction)
{
    return godot::Math::rad_to_deg(std::asin(std::clamp(direction[1], -1.0f, 1.0f)));
}

// From 0 at the first height to 1 at the second.
float rise(float from, float to, float height)
{
    const float part = std::clamp((height - from) / (to - from), 0.0f, 1.0f);
    return part * part * (3 - 2 * part);
}

// What the air leaves of the sun's light: all of it when it's high, and only red near the horizon.
godot::Color sunlightAt(float height)
{
    struct Step
    {
        float height;
        godot::Color colour;
    };
    static const std::array<Step, 4> Steps{{{0, {1, 0.32f, 0.14f}},
                                            {6, {1, 0.58f, 0.3f}},
                                            {14, {1, 0.82f, 0.62f}},
                                            {25, {1, 1, 1}}}};
    for (std::size_t i = 1; i < Steps.size(); ++i) {
        if (height < Steps[i].height) {
            const float part = (height - Steps[i - 1].height)
                    / (Steps[i].height - Steps[i - 1].height);
            return Steps[i - 1].colour.lerp(Steps[i].colour, std::max(part, 0.0f));
        }
    }
    return Steps.back().colour;
}

// Lights without energy are hidden, as each one with shadows leaves less of them for the others.
void shine(godot::Light3D &light, const std::array<float, 3> &from, const godot::Color &colour,
           float energy)
{
    light.set_visible(energy > 0.001f);
    light.set_color(workingColour(colour));
    light.set_param(godot::Light3D::PARAM_ENERGY, energy);
    light.set_basis(godot::Basis::looking_at(-toGodot(from)));
}

} // namespace

void RubiKaSky::_bind_methods()
{
}

bool RubiKaSky::setTime(const godot::String &text)
{
    const auto *time = godot::Time::get_singleton();
    const godot::PackedStringArray parts = text.split("T");
    const godot::String clock = parts[parts.size() - 1];
    const godot::PackedStringArray numbers = clock.split(":");
    if (parts.size() > 2 || numbers.size() < 2 || numbers.size() > 3)
        return false;
    for (const godot::String &number : numbers) {
        if (!number.is_valid_int())
            return false;
    }
    if (numbers[0].to_int() < 0 || numbers[0].to_int() > 23 || numbers[1].to_int() < 0
        || numbers[1].to_int() > 59)
        return false;
    const godot::String date = parts.size() == 2 ? parts[0] : time->get_date_string_from_system();
    m_start = double(time->get_unix_time_from_datetime_string(date + godot::String("T00:00:00")));
    if (m_start <= 0)
        return false;
    m_start += double(numbers[0].to_int() * 3600 + numbers[1].to_int() * 60
                      + (numbers.size() == 3 ? numbers[2].to_int() : 0));
    return true;
}

double RubiKaSky::now() const
{
    const auto *time = godot::Time::get_singleton();
    const double running = double(time->get_ticks_msec()) / 1000;
    if (m_start > 0)
        return m_start + running * m_speed;
    const godot::Dictionary zone = time->get_time_zone_from_system();
    const double own = time->get_unix_time_from_system() + double(zone["bias"]) * 60;
    return own + running * (m_speed - 1);
}

godot::String RubiKaSky::timeText() const
{
    return godot::Time::get_singleton()->get_datetime_string_from_unix_time(std::int64_t(now()));
}

void RubiKaSky::prepare(const ResourceDatabase &database)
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

DesertWeather RubiKaSky::weatherAt(double time) const
{
    if (!m_sand)
        return {};
    // The time is that of the player's zone, and the weather goes by universal time.
    const godot::Dictionary zone = godot::Time::get_singleton()->get_time_zone_from_system();
    DesertWeather weather = desertWeatherAt(time - double(zone["bias"]) * 60);
    weather.cirrus = m_cirrus.value_or(weather.cirrus);
    weather.kind = m_cirrusKind.value_or(weather.kind);
    if (m_whiteChristmas)
        weather.storm = 0; // no sand blows over snow (Joe)
    weather.storm = m_storm.value_or(weather.storm);
    return weather;
}

bool RubiKaSky::showIn(const godot::WorldEnvironment &world, std::uint32_t playfield)
{
    const godot::Ref<godot::Environment> environment = world.get_environment();
    const godot::Ref<godot::Sky> sky = environment.is_valid() ? environment->get_sky()
                                                              : godot::Ref<godot::Sky>();
    m_material = sky.is_valid() ? sky->get_material() : godot::Ref<godot::Material>();
    if (m_material.is_null())
        return false;

    const auto find = [this](const char *name, Light &light) {
        light.node = get_node<godot::Light3D>(name);
        if (!light.node)
            return false;
        light.colour = light.node->get_color();
        light.energy = light.node->get_param(godot::Light3D::PARAM_ENERGY);
        return true;
    };
    if (!find("Sun", m_sun) || !find("SmallSun", m_smallSun) || !find("LargeMoon", m_moons[0])
        || !find("SmallMoon", m_moons[1]) || !find("MediumMoon", m_moons[2]))
        return false;
    if (biomeOf(playfield) == Biome::Desert) {
        m_sand = get_node<SandStorm>("Sand");
        if (!m_sand || !m_sand->load())
            return false;
    }
    if (m_whiteChristmas) {
        m_snowFall = get_node<SnowFall>("Snow");
        if (!m_snowFall || !m_snowFall->load())
            return false;
    }
    if (hasAurorae(playfield)) {
        m_aurora = get_node<godot::GeometryInstance3D>("Aurora");
        m_auroraMaterial = m_aurora ? m_aurora->get_material_override()
                                    : godot::Ref<godot::Material>();
        if (m_auroraMaterial.is_null())
            return false;
    }
    m_nightColour = environment->get_ambient_light_color();

    godot::PackedColorArray colours;
    for (const Light &moon : m_moons)
        colours.push_back(moon.colour);
    m_material->set_shader_parameter("moon_colours", colours);
    godot::PackedFloat32Array sunRadii;
    sunRadii.push_back(SkyMotion::LargeSunRadius);
    sunRadii.push_back(SkyMotion::SmallSunRadius);
    godot::PackedFloat32Array moonRadii;
    for (const float radius : SkyMotion::MoonRadii)
        moonRadii.push_back(radius);
    m_material->set_shader_parameter("sun_radii", sunRadii);
    m_material->set_shader_parameter("moon_radii", moonRadii);
    m_material->set_shader_parameter("latitude", SkyMotion::Latitude);
    m_material->set_shader_parameter("has_moons", m_moonPicture.has_value());
    if (m_moonPicture)
        m_material->set_shader_parameter(
                "moon_picture", createTexture(m_moonPicture->pixels, m_moonPicture->width,
                                              m_moonPicture->height, godot::Image::FORMAT_RGBA8,
                                              true));
    if (m_work)
        m_material->set_shader_parameter(
                "stars", createTexture(m_map, MapWidth, MapHeight, godot::Image::FORMAT_RGB8,
                                       false));
    m_work.reset();
    m_map = {};
    m_environment = environment;
    update(now());
    return true;
}

void RubiKaSky::_process(double)
{
    if (m_environment.is_null())
        return;
    paintClouds();
    if (m_aurora && m_aurora->is_visible())
        m_auroraMaterial->set_shader_parameter("aurora_seconds", auroraSeconds());
    const double time = now();
    if (std::abs(time - m_shown) >= UpdateStep) // every update renders the sky's light anew
        update(time);
    else if (m_cyclesAurorae)
        showAurora(time); // or it would fade in steps
    // The rings turn fast enough to see (Joe), so they move every frame, or they would jump.
    godot::PackedFloat32Array rings;
    for (const float turn : skyAt(time).ringTurns)
        rings.push_back(turn);
    m_material->set_shader_parameter("ring_turns", rings);
}

// Starts to paint them when they are needed, and shows them once they are ready.
void RubiKaSky::paintClouds()
{
    if (!m_cloudWork) {
        const DesertWeather weather = weatherAt(m_shown);
        if (weather.cirrus <= 0 || weather.kind == m_clouds)
            return;
        m_clouds = weather.kind;
        m_material->set_shader_parameter("cloud_map", godot::Variant()); // none of the last kind
        m_cloudPainter.emplace(weather.kind, CloudMapSize);
        m_cloudWork = std::make_unique<BackgroundWork>(
                m_cloudPainter->count(), [this](std::size_t i) { m_cloudPainter->paint(i); });
        return;
    }
    if (!m_cloudWork->isFinished())
        return;
    if (m_cloudMap.empty()) { // all are painted, and only the blur is left
        m_cloudMap.resize(1);
        m_cloudWork = std::make_unique<BackgroundWork>(
                1, [this](std::size_t) { m_cloudMap = m_cloudPainter->map(); });
        return;
    }
    m_material->set_shader_parameter("cloud_map",
                                     createTexture(m_cloudMap, CloudMapSize, CloudMapSize,
                                                   godot::Image::FORMAT_R8, true));
    m_cloudWork.reset();
    m_cloudPainter.reset();
    m_cloudMap = {};
}

void RubiKaSky::showAurora(double time)
{
    if (!m_aurora)
        return;
    Aurora aurora = auroraAt(time);
    if (m_auroraKind)
        aurora = {1, *m_auroraKind, aurora.shape};
    if (m_cyclesAurorae) {
        const float turns = auroraSeconds() / CycleSeconds;
        const float since = (turns - std::floor(turns)) * CycleSeconds;
        aurora = {rise(0, 2, since) * (1 - rise(CycleSeconds - 2, CycleSeconds, since)),
                  AuroraKind(int(turns) % AuroraKinds), aurora.shape};
    }
    aurora.strength *= m_auroraClear;
    m_aurora->set_visible(aurora.strength > 0.001f);
    for (const godot::Ref<godot::ShaderMaterial> &material : {m_material, m_auroraMaterial}) {
        material->set_shader_parameter("aurora", aurora.strength);
        material->set_shader_parameter("aurora_kind", std::int32_t(aurora.kind));
        material->set_shader_parameter("aurora_shape", aurora.shape);
        material->set_shader_parameter("aurora_seconds", auroraSeconds());
    }
    m_environment->set_ambient_light_color(workingColour(
            m_nightColour.lerp(AuroraGlow.at(std::size_t(aurora.kind)), 0.3f * aurora.strength)));
}

void RubiKaSky::update(double time)
{
    m_shown = time;
    const SkyState sky = skyAt(time);
    const float largeHeight = degreesUp(sky.largeSun);
    const float smallHeight = degreesUp(sky.smallSun);
    const bool hasMoons = m_moonPicture.has_value(); // or nothing is seen to cover the suns
    const float largeShare =
            hasMoons ? uncovered(sky.largeSun, SkyMotion::LargeSunRadius, sky.moons) : 1;
    const float smallShare =
            hasMoons ? uncovered(sky.smallSun, SkyMotion::SmallSunRadius, sky.moons) : 1;
    // The small sun alone gives a dim dawn, dusk or eclipse.
    const float day = std::max(rise(-10, 8, largeHeight) * std::lerp(0.1f, 1.0f, largeShare),
                               0.35f * rise(-6, 8, smallHeight) * smallShare);
    const float night = 1 - day;

    godot::PackedVector3Array suns;
    suns.push_back(toGodot(sky.largeSun));
    suns.push_back(toGodot(sky.smallSun));
    godot::PackedFloat32Array strengths;
    strengths.push_back(rise(-10, 14, largeHeight));
    strengths.push_back(rise(-10, 14, smallHeight));
    godot::PackedFloat32Array shares;
    shares.push_back(largeShare);
    shares.push_back(smallShare);
    godot::PackedVector3Array moons;
    for (const auto &moon : sky.moons)
        moons.push_back(toGodot(moon));
    godot::PackedFloat32Array rings;
    for (const float turn : sky.ringTurns)
        rings.push_back(turn);
    m_material->set_shader_parameter("day", day);
    m_material->set_shader_parameter("twilight",
                                     rise(-14, -1, largeHeight) * (1 - rise(3, 18, largeHeight)));
    m_material->set_shader_parameter("sun_directions", suns);
    m_material->set_shader_parameter("sun_strengths", strengths);
    m_material->set_shader_parameter("sun_shares", shares);
    m_material->set_shader_parameter("moon_directions", moons);
    m_material->set_shader_parameter("ring_turns", rings);

    const DesertWeather weather = weatherAt(time);
    const float storm = weather.storm;
    const float throughSand = std::lerp(1.0f, 0.15f, storm);
    // The sand is as bright as the light that falls on it, and redder when the sun is low.
    const godot::Color low = sunlightAt(largeHeight).lerp(godot::Color(1, 1, 1), 0.4f);
    const godot::Color sand = (SandColour.srgb_to_linear() * std::lerp(0.055f, 0.8f, day)
                               * low.lerp(godot::Color(1, 1, 1), night))
                                      .linear_to_srgb();
    m_material->set_shader_parameter("cirrus", weather.cirrus);
    m_material->set_shader_parameter("cloud_drift",
                                     godot::Vector2(weather.drift[0], weather.drift[1]));
    m_material->set_shader_parameter("storm", storm);
    m_material->set_shader_parameter("sand_colour", sand);
    m_environment->set_fog_enabled(storm > 0);
    m_environment->set_fog_density(ThickestSand * storm * storm);
    m_environment->set_fog_light_color(workingColour(sand));
    if (m_sand)
        m_sand->setStorm(storm);
    if (m_snowFall) {
        // The weather goes by universal time, as the sand's does.
        const godot::Dictionary zone = godot::Time::get_singleton()->get_time_zone_from_system();
        m_snowFall->setSnowfall(
                m_snowfall.value_or(snowfallAt(time - double(zone["bias"]) * 60)));
    }

    shine(*m_sun.node, sky.largeSun, m_sun.colour * sunlightAt(largeHeight),
          m_sun.energy * rise(-1.5f, 10, largeHeight) * largeShare * throughSand);
    shine(*m_smallSun.node, sky.smallSun, m_smallSun.colour * sunlightAt(smallHeight),
          m_sun.energy * SmallSunStrength * rise(-1.5f, 10, smallHeight) * smallShare * throughSand);
    // Things only have one shadow: the small sun's gives way to the large one's when that rises.
    const float shadow = 1 - rise(0, 12, largeHeight) * largeShare;
    m_smallSun.node->set_shadow(shadow > 0.01f);
    m_smallSun.node->set_param(godot::Light3D::PARAM_SHADOW_OPACITY, shadow);
    for (std::size_t i = 0; i < m_moons.size(); ++i) {
        const auto &moon = sky.moons[i];
        // As much as we see of its lit side: all of it when it's opposite the sun.
        const float lit = (1 - (moon[0] * sky.largeSun[0] + moon[1] * sky.largeSun[1]
                                + moon[2] * sky.largeSun[2]))
                / 2;
        shine(*m_moons[i].node, moon, m_moons[i].colour,
              m_moons[i].energy * lit * night * rise(-3, 10, degreesUp(moon)) * throughSand);
    }
    m_auroraClear = night * night * (1 - storm) * (1 - storm); // none by day, or behind the sand
    showAurora(time);
    // By day the sky lights the shadows, and by night a dim colour of the scene's does.
    m_environment->set_ambient_light_sky_contribution(day);
    m_lampLight = 1 - rise(0.35f, 0.75f, day * std::lerp(1.0f, 0.4f, storm));
    // For shaders that add light of their own.
    m_daylight = std::lerp(NightLight, 1.0f, day * std::lerp(1.0f, 0.5f, storm));
    godot::RenderingServer::get_singleton()->global_shader_parameter_set("daylight", m_daylight);
}

} // namespace neweden

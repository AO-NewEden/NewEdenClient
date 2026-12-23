// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "aurora.h"
#include "background_work.h"
#include "cirrus_map.h"
#include "mipmaps.h"
#include "model.h"
#include "sand_storm.h"
#include "snow_fall.h"
#include "sky_dome.h"
#include "weather.h"

#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/light3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/world_environment.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace neweden {

class ResourceDatabase;

// Rubi-Ka's sky, and the light it gives: two suns, three moons of different colours, the rings, and
// the original game's stars. It follows the player's own clock, see sky_motion.h.
//
// Deserts have weather too, the same for everyone at the same moment, see weather.h. When its time is
// changed, the weather is that of the changed time.
//
// Its scene has to contain a DirectionalLight3D "Sun", for the large one, "SmallSun", and one for each
// moon, "LargeMoon", "SmallMoon" and "MediumMoon". Their colour and energy are those high in the sky,
// but the small sun is always half as strong as the large one. It turns them itself. It also needs a SandStorm "Sand", a SnowFall "Snow", and a GeometryInstance3D "Aurora" with
// aurora.gdshader, see aurora.h.
class RubiKaSky : public godot::Node3D
{
    GDCLASS(RubiKaSky, godot::Node3D)

public:
    // Shows another time than the player's: text such as "13:30" or "2026-12-31T13:30". It goes on
    // from there, speed times as fast as real time. Returns false if it isn't a time.
    bool setTime(const godot::String &text);
    void setSpeed(double speed) { m_speed = speed; }

    // These fix a part of the weather in deserts. Numbers are from 0 to 1.
    void setCirrus(float cirrus) { m_cirrus = cirrus; }
    void setCirrusKind(CirrusKind kind) { m_cirrusKind = kind; }
    void setStorm(float storm) { m_storm = storm; }

    // Lets snow fall during the white Christmas. Call it before showIn().
    void setWhiteChristmas(bool on) { m_whiteChristmas = on; }
    // Fixes how hard it snows then, from 0 to 1.
    void setSnowfall(float snowfall) { m_snowfall = snowfall; }

    // Shows an aurora of this kind every night, in the playfields that have them.
    void setAurora(AuroraKind kind) { m_auroraKind = kind; }

    // The same, with one kind after the other.
    void cycleAurorae() { m_cyclesAurorae = true; }

    // The time it shows, as setTime() takes it.
    godot::String timeText() const;

    // From 0 to 1: how bright lamps are, which go on when it gets dark.
    float lampLight() const { return m_lampLight; }
    // How bright what lights itself should be: 1 by day, and near 0 at night.
    float daylight() const { return m_daylight; }
    // The large sun's light, as it's turned and lit now; null before the sky is shown.
    const godot::Light3D *sunLight() const { return m_sun.node; }

    // Starts to prepare the stars in the background. What can't be read is left out, with a warning.
    void prepare(const ResourceDatabase &database);

    std::size_t count() const { return m_work ? m_work->count() : 0; }
    std::size_t done() const { return m_work ? m_work->done() : 0; }
    bool isFinished() const { return !m_work || m_work->isFinished(); }

    // Shows it in a world with sky.gdshader, once it's finished, as it is above a playfield. Returns
    // false if that, a light, the sand or the aurora is missing.
    bool showIn(const godot::WorldEnvironment &world, std::uint32_t playfield);

    void _process(double seconds) override;

protected:
    static void _bind_methods();

private:
    // A light with its colour and energy from the scene.
    struct Light
    {
        godot::Light3D *node = nullptr;
        godot::Color colour;
        float energy = 0;
    };

    double now() const;
    void update(double time);
    DesertWeather weatherAt(double time) const;
    void paintClouds();
    void showAurora(double time);

    double m_start = 0; // the time shown when the program started; 0 for the player's own
    double m_speed = 1;
    double m_shown = 0; // the time of the last update
    float m_lampLight = 0;
    float m_daylight = 1;
    std::optional<float> m_cirrus; // instead of the weather's own
    std::optional<CirrusKind> m_cirrusKind;
    std::optional<float> m_storm;
    SandStorm *m_sand = nullptr; // null where there is no desert
    bool m_whiteChristmas = false;
    std::optional<float> m_snowfall; // instead of the weather's own
    SnowFall *m_snowFall = nullptr; // null unless it snows
    std::optional<AuroraKind> m_auroraKind; // of every night, instead of the night's own
    bool m_cyclesAurorae = false;
    float m_auroraClear = 0; // how much of an aurora could be seen at the last update
    godot::GeometryInstance3D *m_aurora = nullptr; // null where there are none
    godot::Ref<godot::ShaderMaterial> m_auroraMaterial;
    godot::Color m_nightColour; // the scene's ambient light

    godot::Ref<godot::Environment> m_environment; // null until it's shown
    godot::Ref<godot::ShaderMaterial> m_material;
    Light m_sun;
    Light m_smallSun;
    std::array<Light, 3> m_moons; // in the order of SkyState::moons

    std::optional<Model> m_stars;
    std::optional<TextureImage> m_starPicture;
    std::optional<TextureImage> m_moonPicture;
    std::optional<SkyPainter> m_painter;
    std::vector<std::byte> m_map;
    std::unique_ptr<BackgroundWork> m_work; // after all that it uses

    // The clouds are painted when some form, as most of the time there are none.
    std::optional<CirrusKind> m_clouds; // the kind that is painted, or being painted
    std::optional<CirrusPainter> m_cloudPainter;
    std::vector<std::byte> m_cloudMap; // empty until all are painted
    std::unique_ptr<BackgroundWork> m_cloudWork; // after both that it uses
};

} // namespace neweden

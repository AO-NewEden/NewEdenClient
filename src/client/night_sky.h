// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "background_work.h"
#include "mipmaps.h"
#include "model.h"
#include "sky_dome.h"

#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/world_environment.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace neweden {

class ResourceDatabase;

// Rubi-Ka's night: the original game's stars and galaxies, and its three moons. Each moon is a light
// of its own colour, too.
//
// Its scene has to contain a DirectionalLight3D for each of them, named "Large", "Small" and
// "Medium", which shine from where they stand in the sky.
class NightSky : public godot::Node3D
{
    GDCLASS(NightSky, godot::Node3D)

public:
    // Starts to prepare the sky in the background. What can't be read is left out, with a warning.
    void prepare(const ResourceDatabase &database);

    std::size_t count() const { return m_work ? m_work->count() : 0; }
    std::size_t done() const { return m_work ? m_work->done() : 0; }
    bool isFinished() const { return !m_work || m_work->isFinished(); }

    // Shows it, once it's finished. Returns false if the material or the lights are missing.
    bool replaceSky(godot::WorldEnvironment &world);

protected:
    static void _bind_methods();

private:
    std::optional<Model> m_stars;
    std::optional<TextureImage> m_starPicture;
    std::optional<TextureImage> m_moonPicture;
    std::optional<SkyPainter> m_painter;
    std::vector<std::byte> m_map;
    std::unique_ptr<BackgroundWork> m_work; // last, because it uses all the others
};

} // namespace neweden

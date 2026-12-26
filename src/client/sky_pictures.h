// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "background_work.h"
#include "mipmaps.h"
#include "model.h"
#include "sky_dome.h"

#include <godot_cpp/classes/image.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

namespace neweden {

class ResourceDatabase;

// Makes the pictures that RubiKaSky needs from the original game's.
class SkyPictures
{
public:
    // Starts to paint the stars in the background. What can't be read is left out, with a warning.
    explicit SkyPictures(const ResourceDatabase &database);

    std::size_t count() const { return m_work ? m_work->count() : 0; }
    std::size_t done() const { return m_work ? m_work->done() : 0; }
    bool isFinished() const { return !m_work || m_work->isFinished(); }

    // A map of the sky at night, as SkyPainter unrolls it. Null if there is none. Only once it's
    // finished.
    godot::Ref<godot::Image> stars() const;

    // What the moons look like, with mipmaps. Null if there is none.
    godot::Ref<godot::Image> moon() const;

private:
    std::optional<Model> m_stars;
    std::optional<TextureImage> m_starPicture;
    std::optional<TextureImage> m_moonPicture;
    std::optional<SkyPainter> m_painter;
    std::vector<std::byte> m_map;
    std::unique_ptr<BackgroundWork> m_work; // after all that it uses
};

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <godot_cpp/classes/mesh_instance3d.hpp>

#include <cstdint>
#include <string>

namespace neweden {

class ResourceDatabase;

// Draws the water, lava and other liquids of an outdoor playfield.
class LiquidSurface : public godot::MeshInstance3D
{
    GDCLASS(LiquidSurface, godot::MeshInstance3D)

public:
    // Replaces the liquids. Returns false and sets error if they can't be drawn. A dry playfield is
    // no error.
    bool load(const ResourceDatabase &database, std::uint32_t playfield, std::string &error);

protected:
    static void _bind_methods();
};

} // namespace neweden

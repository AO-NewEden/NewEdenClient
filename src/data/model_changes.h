// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "model.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace neweden {

// A change to how a part of a model is drawn.
struct PartChange
{
    enum class Kind {
        // Drawn as a mesh of its own within its object. Godot draws the see-through parts of one
        // mesh in no fixed order, so a neon logo hung in front of a sign's boards can come out
        // behind them; as a mesh of its own, it is sorted by where it is.
        Separate,
        // Drawn from the front of its triangles only, though its material has two sides. Also
        // separate.
        OneSided,
    };

    Kind kind = Kind::Separate;
    std::uint32_t model = 0;
    std::size_t part = 0; // counted from 0, in the order of the model's record
};

struct ModelChanges
{
    std::vector<PartChange> parts;
    // ObjectTextures that light up at night, wherever they are used, like the covers of lamps.
    std::vector<std::uint32_t> glowingTextures;
};

// Reads lines of "separate <model> part <part>", "one-sided <model> part <part>" and
// "glow texture <texture>". Lines starting with # and empty ones are left out. Returns nothing, and
// says which line in error, if one can't be read.
std::optional<ModelChanges> readModelChanges(std::string_view text, std::string &error);

// Applies the changes to the parts of the model with this id. Parts it doesn't have are left out.
void applyModelChanges(std::span<const PartChange> changes, std::uint32_t id, Model &model);

} // namespace neweden

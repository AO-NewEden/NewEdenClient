// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "playfield_ground.h"
#include "playfield_water.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace neweden {

// A body of still liquid. Its planes in the game's files only tell its level: its liquid lies
// wherever the ground is lower than that, joined to the planes. Where that low ground goes on
// past the planes, the liquid runs out over the rim there: a spill, as at the top of a fall.
struct WaterBody
{
    std::uint32_t type = 0; // the still type of its triangles
    // The average of its planes' heights. They give the level at each place: a river's step down
    // along it, so it has no one level.
    float level = 0;
    float lowest = 0; // of its planes' corners
    float highest = 0;
    std::vector<std::size_t> triangles; // of the liquid given
    // The ground's grid points under its liquid, as row * gridWidth + column.
    std::vector<std::uint32_t> points;
    // Its liquid's level at each of them: between that and the ground there, all is liquid.
    std::vector<float> levels;
    // Points just past its planes where the ground is still lower than its level: where its
    // liquid runs out. Each group of neighbouring ones is one spill.
    std::vector<std::vector<std::uint32_t>> spills;
    // For each spill, the body its liquid runs down into (by index), if the ground leads to one.
    std::vector<std::optional<std::size_t>> spillsInto;
    std::vector<float> spillLevels; // for each spill, the level its liquid spills from
};

// Bodies of still liquid joined by what spills from one into another: one stretch of moving
// liquid, which runs from the highest of them down. Indices into the bodies.
struct WaterStretch
{
    std::vector<std::size_t> bodies;
};

// Every body of still liquid of the playfield, except lava. Reach is how many of the ground's
// points past its planes the low ground may go on before that counts as a spill, so that a shore
// drawn a little short of the ground's isn't one.
std::vector<WaterBody> findWaterBodies(std::span<const WaterTriangle> water,
                                       const PlayfieldGround &ground, int reach = 2);

// The bodies joined by spills, each stretch once; bodies that nothing spills into or out of are
// in none.
std::vector<WaterStretch> findWaterStretches(std::span<const WaterBody> bodies);

} // namespace neweden

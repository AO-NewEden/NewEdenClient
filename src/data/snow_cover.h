// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "model.h"

#include <array>
#include <cstdint>
#include <vector>

namespace neweden {

// Snow on objects is a cover of its own over each model, made as snow generators for game engines
// make it: the surfaces that catch snow fill a volume of snow above them, which is blurred so that
// it has no hard edges or flat sides, and the blurred volume's surface becomes the cover. It rounds
// over the edges of roofs and ledges like lying snow.
namespace SnowCover {
constexpr float Depth = 0.5f; // metres, on a large level surface (Joe decided)
constexpr float Cell = 0.1f; // metres between the samples of the snow's volume
constexpr float Softness = 0.15f; // metres: how far the volume is blurred, which rounds its edges
constexpr float Below = 0.1f; // metres the volume reaches into the surface, out of sight
constexpr float FullArea = 16; // square metres of joined level surface for full depth (Joe)
constexpr float FullSlopeCosine = 0.8192f; // full depth up to 35 degrees
constexpr float LeastSlopeCosine = 0.7071f; // none from 45 degrees on (Joe decided)
constexpr std::size_t MostBlocks = 30000; // of the volume's 8 by 8 by 8 samples; more is left out
constexpr std::size_t MostColumns = 4000000; // cells seen from above; a larger model gets none
} // namespace SnowCover

struct SnowCoverMesh
{
    std::vector<std::array<float, 3>> positions; // in the model's coordinates
    std::vector<std::array<float, 3>> normals; // of length 1, out of the snow
    // For each vertex, in model units: how far it is above the surface the snow lies on, plus a
    // little. Lowering it that far puts it out of sight, where something covers it from the sky.
    std::vector<float> heights;
    std::vector<std::uint32_t> corners; // three for each triangle, anticlockwise from the front
};

// The snow over the model's solid parts. Up is the world's up in the model's coordinates, and
// metres how many metres one unit of the model is where it stands. Snow lies on the top surfaces
// that face up by less than 45 degrees (Joe decided): nothing of the model may be over them. Each
// patch of such surface gets less, the smaller it is (Joe decided). Empty if no snow lies on it.
SnowCoverMesh makeSnowCover(const Model &model, std::array<float, 3> up, float metres);

} // namespace neweden

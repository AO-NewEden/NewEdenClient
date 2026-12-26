// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "liquid_shape.h"
#include "playfield_ground.h"
#include "playfield_water.h"
#include "river_path.h"
#include "water_bodies.h"
#include "water_layout.h"

#include <cstdint>
#include <span>
#include <vector>

namespace neweden {

// The water of a playfield as its simulation and its drawing take it: the bodies of water, the ways
// it runs through them, and its falls.
struct PlacedWater
{
    struct Fall
    {
        std::uint32_t kind = 0; // one of StillLiquid
        FallGuide guide;
        float flow = 0; // cubic metres a second; 0 for what the ground lets over its lip
    };

    std::vector<WaterBody> bodies;
    RiverNetwork network;
    std::vector<Fall> falls;
};

// Turns placed water into that. The lakes and rivers of a kind that join at about the same level are
// one body, so that nothing separates them; where a river ends well above other water, or at a fall,
// its body ends. What each of them states is taken as it is, and nothing is decided by its shape:
//
// - A lake has water wherever the ground inside its outline is lower than its level. If it stands
//   still, nothing leads its water anywhere. Otherwise it drifts to its falls.
// - A river has water as far as its width reaches, and on to the bank if that's within one of the
//   ground's cells, but not past a bank. It runs as fast as its flow takes.
// - A fall takes as much out of the water it begins at as its flow is.
PlacedWater placeWater(const WaterLayout &layout, const PlayfieldGround &ground);

// The water's surfaces and its falls, for what only asks where water is, and what kind. It has the
// types of a playfield's own water: those of falls are odd.
std::vector<WaterTriangle> trianglesOf(const PlacedWater &water, const PlayfieldGround &ground);

} // namespace neweden

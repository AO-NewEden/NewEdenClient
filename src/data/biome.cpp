// SPDX-License-Identifier: GPL-3.0-only
#include "biome.h"

#include "playfield_water.h"

namespace neweden {

// We found nothing in the game's files that says it, so this goes by the playfields' names and the
// colours of their ground.
Biome biomeOf(std::uint32_t playfield)
{
    switch (playfield) {
    case 505: // Avalon
    case 540: // Old Athen
    case 551: // Wailing Wastes
    case 560: // Mort
    case 565: // Newland Desert
    case 566: // Newland City
    case 567: // Newland
    case 570: // The Perpetual Wastelands
    case 585: // Aegean
    case 586: // Wartorn Valley
    case 647: // Greater Tir County
    case 4582: // ICC Shuttleport
    case 5001: // Playa del Desierto
    case 6003: // The Dig Site
    case 6101: // Three Craters West
    case 6102: // Three Craters East
        return Biome::Desert;
    case 4005: // Burning Marshes
    case 4312: // Nascense Swamp
        return Biome::Swamp;
    case 800: // Borealis
        return Biome::Mountain;
    default:
        return Biome::Green;
    }
}

bool isInland(std::uint32_t playfield)
{
    return playfield == 566 // Newland City, by the lake in Newland
            || playfield == 585 // Aegean, with a river along two sides
            || playfield == 800 // Borealis, above a mountain lake
            || playfield == 4872 // Adonis City, whose lake falls over the edges of its island
            || playfield == 4880; // Upper Scheol, with a lake that falls into the abyss
}

PlainWater plainWaterOf(std::uint32_t playfield)
{
    switch (playfield) {
    case 585: // Aegean
    case 586: // Wartorn Valley, with the end of the same river
        return PlainWater::Muddy;
    case 670: // Clondyke
        return PlainWater::Brown;
    case 565: // Newland Desert
    case 566: // Newland City, by the lake in Newland
    case 567: // Newland
        return PlainWater::Blue;
    default:
        return PlainWater::OfBiome;
    }
}

bool mirrorsLand(Biome biome, std::uint32_t liquidType)
{
    return liquidType == StillLiquid::Plain || liquidType == StillLiquid::Swamp
            || liquidType == StillLiquid::BlueGreen
            || (liquidType == StillLiquid::Brown && biome == Biome::Desert); // elsewhere it's mud
}

} // namespace neweden

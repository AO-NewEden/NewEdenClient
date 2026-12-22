// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <array>

namespace neweden {

// Where everything in Rubi-Ka's sky is. Directions have length 1 and are in the game's coordinates:
// x points east, y up and z north.
//
// The suns, the moons and the rings share the plane of the planet's equator. North of it, that is an
// arch from east to west, highest in the south.
struct SkyState
{
    std::array<float, 3> largeSun{};
    std::array<float, 3> smallSun{};
    std::array<std::array<float, 3>, 3> moons{}; // the large, the small and the medium one
    // How far each ring has turned past the ground, in turns from 0 to 1, eastwards. From the inner
    // ring to the outer one.
    std::array<float, 3> ringTurns{};
};

namespace SkyMotion {
constexpr double DayLength = 6 * 3600; // seconds, half of it with the large sun in the sky
constexpr double SmallSunDay = 7.1 * 3600; // from one rise of the small sun to its next
constexpr double Latitude = 37.45; // degrees north
constexpr float LargeSunRadius = 2.4f; // degrees, as we see it
constexpr float SmallSunRadius = 1.1f;
// Degrees. The game's models of them, seen from the middle of its sky, would be half as large again
// as the game shows them (Joe).
constexpr std::array<float, 3> MoonRadii{8, 2, 4};
} // namespace SkyMotion

// Time is what the player's own clock shows, in seconds since the start of 1970. The large sun rises
// at midnight, and then every DayLength.
//
// The planet's turning moves everything from east to west. The small sun falls behind the large one,
// so it's up with it on some days, and alone in some nights. Every moon and ring has an orbit of its
// own too, slower the farther out it is.
SkyState skyAt(double time);

// How much of a sun the moons leave uncovered, from 0 in a total eclipse to 1. Sun is one of the
// directions in the sky, and the radius is in degrees.
float uncovered(const std::array<float, 3> &sun, float radius,
                const std::array<std::array<float, 3>, 3> &moons);

} // namespace neweden

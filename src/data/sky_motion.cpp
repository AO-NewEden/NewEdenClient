// SPDX-License-Identifier: GPL-3.0-only
#include "sky_motion.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>

namespace neweden {

namespace {

constexpr double SunsApart = 16; // degrees at most, as the original's files have them
constexpr double SunOrbit = 31 * 3600; // seconds, of the suns around each other

struct Moon
{
    double distance; // from the planet's middle, in its radii
    double start; // degrees past the top of the arch at time 0
};
constexpr std::array<Moon, 3> Moons{{{9, 40}, {20, 250}, {14, 140}}};
constexpr std::array<double, 3> RingDistances{1.47, 1.95, 2.7};

// Seconds. Moons with short orbits pass the suns quickly, so that no eclipse lasts most of a day.
constexpr double LargeMoonOrbit = 11.7 * 3600;
// The rings are slower than the moons' orbits ask for, to drift calmly past.
constexpr double InnerRingOrbit = 1.3 * 3600;

// How long an orbit takes, if one at another distance takes that long: Kepler's third law.
double orbitAt(double distance, double known, double knownOrbit)
{
    return knownOrbit * std::pow(distance / known, 1.5);
}

double turns(double time, double length)
{
    const double all = time / length;
    return all - std::floor(all);
}

// The direction of a place on the plane, in degrees westwards from the top of the arch. Near things
// are seen lower than far ones, because we don't stand in the planet's middle.
std::array<float, 3> onPlane(double degrees,
                             double distance = std::numeric_limits<double>::infinity())
{
    constexpr double Radians = std::numbers::pi / 180;
    const double angle = degrees * Radians;
    const double latitude = SkyMotion::Latitude * Radians;
    const double x = -std::sin(angle);
    const double y = std::cos(angle) * std::cos(latitude) - 1 / distance;
    const double z = -std::cos(angle) * std::sin(latitude);
    const double length = std::hypot(x, y, z);
    return {float(x / length), float(y / length), float(z / length)};
}

} // namespace

SkyState skyAt(double time)
{
    constexpr double AtSunrise = -90;
    const double turned = 360 * turns(time, SkyMotion::DayLength);
    const double sun = AtSunrise + turned;

    SkyState result;
    result.largeSun = onPlane(sun);
    result.smallSun = onPlane(
            sun + SunsApart * std::sin(2 * std::numbers::pi * turns(time, SunOrbit)));
    for (std::size_t i = 0; i < Moons.size(); ++i) {
        const Moon &moon = Moons[i];
        const double orbit = orbitAt(moon.distance, Moons[0].distance, LargeMoonOrbit);
        const double orbited = 360 * turns(time, orbit);
        result.moons[i] = onPlane(moon.start + turned - orbited, moon.distance);
    }
    for (std::size_t i = 0; i < RingDistances.size(); ++i) {
        const double orbit = orbitAt(RingDistances[i], RingDistances[0], InnerRingOrbit);
        const double ahead = turns(time, orbit) - turned / 360;
        result.ringTurns[i] = float(ahead - std::floor(ahead));
    }
    return result;
}

float uncovered(const std::array<float, 3> &sun, float radius,
                const std::array<std::array<float, 3>, 3> &moons)
{
    float least = 1;
    for (std::size_t i = 0; i < moons.size(); ++i) {
        const auto &moon = moons[i];
        const float cosine = sun[0] * moon[0] + sun[1] * moon[1] + sun[2] * moon[2];
        const float apart = std::acos(std::clamp(cosine, -1.0f, 1.0f))
                * 180 / std::numbers::pi_v<float>;
        // The moons are larger than the suns, so their edge is nearly straight across a sun.
        const float place = std::clamp(
                (apart - SkyMotion::MoonRadii[i]) / radius, -1.0f, 1.0f);
        const float share = 0.5f
                + (place * std::sqrt(1 - place * place) + std::asin(place))
                        / std::numbers::pi_v<float>;
        least = std::min(least, share);
    }
    return std::clamp(least, 0.0f, 1.0f);
}

} // namespace neweden

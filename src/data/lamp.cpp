// SPDX-License-Identifier: GPL-3.0-only
#include "lamp.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace neweden {

namespace {

using Vector = std::array<float, 3>;

constexpr float InFront = 0.5f; // metres from the cover's middle, clear of its frame
constexpr float LeastFacing = 0.2f; // of 1; covers with less face all around, such as tubes
constexpr int Bright = 160; // of 255, in a pixel's strongest colour

} // namespace

bool isLampCover(std::uint32_t texture)
{
    // Found by looking at the pictures of materials with an emissive colour.
    constexpr std::array<std::uint32_t, 3> Textures{
            6190, // street lamps
            6186, // lamps on towers
            30025, // tubes on outpost houses
    };
    return std::ranges::find(Textures, texture) != Textures.end();
}

std::vector<LampLight> lampLightsOf(const Model &model)
{
    std::vector<LampLight> result;
    for (const Model::Part &part : model.parts) {
        if (part.material >= model.materials.size())
            continue;
        const auto &textures = model.materials[part.material].textures;
        if (textures.empty() || !isLampCover(textures.front()))
            continue;
        LampLight light;
        light.texture = textures.front();
        Vector facing{}; // as long as the area that faces that way
        for (std::size_t i = 0; i + 2 < part.corners.size(); i += 3) {
            const Vector &a = part.vertices[part.corners[i]].position;
            const Vector &b = part.vertices[part.corners[i + 1]].position;
            const Vector &c = part.vertices[part.corners[i + 2]].position;
            const Vector u{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
            const Vector v{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
            const Vector twice{u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2],
                               u[0] * v[1] - u[1] * v[0]};
            const float area = std::hypot(twice[0], twice[1], twice[2]) / 2;
            for (std::size_t axis = 0; axis < 3; ++axis) {
                facing[axis] += twice[axis] / 2;
                light.position[axis] += (a[axis] + b[axis] + c[axis]) / 3 * area;
            }
            light.area += area;
        }
        if (light.area <= 0)
            continue;
        const float length = std::hypot(facing[0], facing[1], facing[2]);
        const float step = length > LeastFacing * light.area ? InFront / length : 0;
        for (std::size_t axis = 0; axis < 3; ++axis)
            light.position[axis] = light.position[axis] / light.area + facing[axis] * step;
        result.push_back(light);
    }
    return result;
}

std::array<float, 3> lampColour(const TextureImage &cover)
{
    std::array<double, 3> sum{};
    std::size_t count = 0;
    for (std::size_t i = 0; i + 3 < cover.pixels.size(); i += 4) {
        std::array<int, 3> pixel{};
        for (std::size_t c = 0; c < 3; ++c)
            pixel[c] = std::to_integer<int>(cover.pixels[i + c]);
        if (std::ranges::max(pixel) < Bright)
            continue;
        for (std::size_t c = 0; c < 3; ++c)
            sum[c] += pixel[c];
        ++count;
    }
    if (count == 0)
        return {1, 1, 1};
    std::array<float, 3> result{};
    for (std::size_t c = 0; c < 3; ++c)
        result[c] = float(sum[c] / double(count) / 255);
    return result;
}

} // namespace neweden

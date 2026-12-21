// SPDX-License-Identifier: GPL-3.0-only
#include "pipe.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <numbers>
#include <utility>
#include <vector>

namespace neweden {

namespace {

using Vector = std::array<float, 3>;

constexpr float SamePlace = 0.001f; // metres
constexpr float NextStart = 7.3f; // metres; pipes side by side have other rust, and joints elsewhere

// Pipes with a bad texture, found by looking at them in the game.
struct BadPipe
{
    std::uint32_t model;
    std::uint32_t part;
    Vector foot; // about the middle of its lower end
};
constexpr std::array<BadPipe, 2> BadPipes{{
        {1419, 10, {2.08f, 0, -9.26f}}, // midtech_building6, beside its door
        {1419, 10, {2.37f, 0, -9.26f}},
}};

Vector operator+(const Vector &a, const Vector &b)
{
    return {a[0] + b[0], a[1] + b[1], a[2] + b[2]};
}

Vector operator-(const Vector &a, const Vector &b)
{
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

Vector operator*(const Vector &a, float factor)
{
    return {a[0] * factor, a[1] * factor, a[2] * factor};
}

float dot(const Vector &a, const Vector &b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

Vector cross(const Vector &a, const Vector &b)
{
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

float length(const Vector &a)
{
    return std::sqrt(dot(a, a));
}

Vector unit(const Vector &a)
{
    const float size = length(a);
    return size > 0 ? a * (1 / size) : a;
}

// The first vertex at the same place, for each vertex: those of different faces are apart.
std::vector<std::size_t> joined(const Model::Part &part)
{
    std::vector<std::size_t> result(part.vertices.size());
    for (std::size_t i = 0; i < result.size(); ++i) {
        result[i] = i;
        for (std::size_t k = 0; k < i; ++k) {
            if (length(part.vertices[i].position - part.vertices[k].position) < SamePlace) {
                result[i] = result[k];
                break;
            }
        }
    }
    return result;
}

using Neighbours = std::map<std::size_t, std::vector<std::size_t>>;

// Everything that can be reached from the first one, nearest first: a list for each step.
std::vector<std::vector<std::size_t>> stepsFrom(std::vector<std::size_t> first,
                                                const Neighbours &neighbours)
{
    std::vector<std::vector<std::size_t>> steps{std::move(first)};
    std::map<std::size_t, bool> seen;
    for (const std::size_t i : steps.front())
        seen[i] = true;
    while (!steps.back().empty()) {
        std::vector<std::size_t> next;
        for (const std::size_t i : steps.back()) {
            const auto found = neighbours.find(i);
            if (found == neighbours.end())
                continue;
            for (const std::size_t k : found->second) {
                if (!std::exchange(seen[k], true))
                    next.push_back(k);
            }
        }
        steps.push_back(std::move(next));
    }
    steps.pop_back();
    return steps;
}

// The pipe's corners in rings, from its lowest open end to the other. Empty if it isn't a pipe.
std::vector<std::vector<std::size_t>> ringsOf(const Model::Part &pipe,
                                              const std::vector<std::size_t> &same)
{
    std::map<std::pair<std::size_t, std::size_t>, int> edges;
    Neighbours neighbours;
    for (std::size_t i = 0; i + 2 < pipe.corners.size(); i += 3) {
        for (std::size_t k = 0; k < 3; ++k) {
            const std::size_t a = same[pipe.corners[i + k]];
            const std::size_t b = same[pipe.corners[i + (k + 1) % 3]];
            if (a != b && ++edges[std::minmax(a, b)] == 1) {
                neighbours[a].push_back(b);
                neighbours[b].push_back(a);
            }
        }
    }

    Neighbours open; // along the open ends, whose edges have only one triangle
    for (const auto &[edge, triangles] : edges) {
        if (triangles == 1) {
            open[edge.first].push_back(edge.second);
            open[edge.second].push_back(edge.first);
        }
    }
    if (open.empty())
        return {};
    const auto lowest = std::ranges::min_element(open, {}, [&pipe](const auto &end) {
        return pipe.vertices[end.first].position[1];
    });
    std::vector<std::size_t> end;
    for (const auto &step : stepsFrom({lowest->first}, open))
        end.insert(end.end(), step.begin(), step.end());

    auto rings = stepsFrom(end, neighbours);
    const bool isPipe = end.size() >= 3 && rings.size() >= 2
            && std::ranges::all_of(rings, [&end](const auto &ring) {
                   return ring.size() == end.size();
               });
    return isPipe ? rings : std::vector<std::vector<std::size_t>>();
}

// The triangles of the part that hang together with the vertex nearest to the place.
Model::Part takePiece(Model::Part &part, const Vector &place)
{
    const std::vector<std::size_t> same = joined(part);
    Neighbours neighbours;
    std::size_t nearest = 0;
    float least = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < part.corners.size(); ++i) {
        const std::size_t corner = same[part.corners[i]];
        neighbours[corner].push_back(same[part.corners[i - i % 3 + (i + 1) % 3]]);
        neighbours[corner].push_back(same[part.corners[i - i % 3 + (i + 2) % 3]]);
        const float distance = length(part.vertices[corner].position - place);
        if (distance < least) {
            least = distance;
            nearest = corner;
        }
    }
    std::vector<bool> isTaken(part.vertices.size());
    for (const auto &step : stepsFrom({nearest}, neighbours)) {
        for (const std::size_t i : step)
            isTaken[i] = true;
    }

    Model::Part piece = part;
    piece.corners.clear();
    std::vector<std::uint16_t> left;
    for (const std::uint16_t corner : part.corners)
        (isTaken[same[corner]] ? piece.corners : left).push_back(corner);
    part.corners = std::move(left);
    return piece;
}

} // namespace

bool wrapPipe(Model::Part &pipe, float start)
{
    if (pipe.corners.size() % 3 != 0
        || std::ranges::any_of(pipe.corners, [&pipe](std::uint16_t corner) {
               return corner >= pipe.vertices.size();
           }))
        return false;
    const std::vector<std::size_t> same = joined(pipe);
    const auto rings = ringsOf(pipe, same);
    if (rings.empty())
        return false;

    std::vector<Vector> middles;
    for (const auto &ring : rings) {
        Vector sum{};
        for (const std::size_t i : ring)
            sum = sum + pipe.vertices[i].position;
        middles.push_back(sum * (1 / float(ring.size())));
    }

    // The side where x is 0 is carried along, so that the texture doesn't twist at a bend.
    std::vector<std::array<float, 2>> places(pipe.vertices.size());
    Vector side = pipe.vertices[rings.front().front()].position - middles.front();
    float along = start;
    for (std::size_t r = 0; r < rings.size(); ++r) {
        if (r > 0)
            along += length(middles[r] - middles[r - 1]);
        const Vector ahead = unit(middles[std::min(r + 1, rings.size() - 1)]
                                  - middles[r > 0 ? r - 1 : 0]);
        side = unit(side - ahead * dot(side, ahead));
        const Vector across = cross(ahead, side);
        for (const std::size_t i : rings[r]) {
            const Vector out = pipe.vertices[i].position - middles[r];
            const float turn = std::atan2(dot(out, across), dot(out, side));
            places[i] = {turn / (2 * std::numbers::pi_v<float>), along + dot(out, ahead)};
        }
    }

    // A triangle can start just before a full turn and end just after it. It continues there, so
    // the vertices on that line are needed twice.
    std::vector<Model::Vertex> vertices;
    std::vector<std::uint16_t> corners;
    std::map<std::pair<std::uint16_t, int>, std::uint16_t> added;
    for (std::size_t i = 0; i < pipe.corners.size(); ++i) {
        const std::uint16_t corner = pipe.corners[i];
        const auto place = places[same[corner]];
        const float first = places[same[pipe.corners[i - i % 3]]][0];
        const int turns = int(std::lround(first - place[0]));
        const auto [found, isNew] = added.try_emplace({corner, turns},
                                                      std::uint16_t(vertices.size()));
        if (isNew) {
            vertices.push_back(pipe.vertices[corner]);
            vertices.back().texturePlace = {place[0] + float(turns), place[1]};
        }
        corners.push_back(found->second);
    }
    pipe.vertices = std::move(vertices);
    pipe.corners = std::move(corners);
    return true;
}

void separatePipes(std::uint32_t id, Model &model)
{
    float start = 0;
    for (const BadPipe &bad : BadPipes) {
        if (bad.model != id)
            continue;
        const auto part = std::ranges::find(model.parts, bad.part, &Model::Part::number);
        if (part == model.parts.end() || part->corners.empty()
            || part->material >= model.materials.size())
            continue;
        Model::Part rest = *part;
        Model::Part pipe = takePiece(rest, bad.foot);
        if (!wrapPipe(pipe, start))
            continue;
        start += NextStart;
        *part = std::move(rest);
        Model::Material material = model.materials[pipe.material];
        material.rustyPipe = true;
        pipe.material = model.materials.size();
        model.materials.push_back(std::move(material));
        model.parts.push_back(std::move(pipe));
    }
}

} // namespace neweden

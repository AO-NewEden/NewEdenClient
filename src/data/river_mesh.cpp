// SPDX-License-Identifier: GPL-3.0-only
#include "river_mesh.h"

#include <algorithm>
#include <cmath>

namespace neweden {

RiverMesh buildRiverMesh(const RiverPath &path, std::size_t squaresAcross, float intoBank)
{
    RiverMesh mesh;
    if (path.points.size() < 2 || squaresAcross == 0)
        return mesh;
    // A step is about as long as the river is wide, as Waterways has it, in whole spaces between
    // the path's points: the strip's rows are the path's points.
    const std::size_t spaces = path.points.size() - 1;
    float length = 0;
    float width = 0;
    for (std::size_t i = 0; i < spaces; ++i)
        length += std::hypot(path.points[i + 1].x - path.points[i].x,
                             path.points[i + 1].z - path.points[i].z);
    for (const RiverPath::Point &point : path.points)
        width += (point.left + point.right) / float(path.points.size());
    const float spacing = length / float(spaces);
    mesh.rowsInStep = std::max<std::size_t>(1, std::size_t(std::lround(width / spacing)));
    mesh.rowsInStep = std::min(mesh.rowsInStep, spaces);
    mesh.steps = (spaces + mesh.rowsInStep - 1) / mesh.rowsInStep;
    mesh.squaresAcross = squaresAcross;
    mesh.mapSide = std::size_t(std::ceil(std::sqrt(float(mesh.steps))));
    const float square = 1.0f / float(mesh.mapSide);

    for (std::size_t step = 0; step < mesh.steps; ++step) {
        // Each step has rows of its own, also where it meets the next: there the two have the
        // same places, and different places in the maps. Its square of the maps is filled column
        // by column, as Waterways fills them.
        const float mapX = float(step / mesh.mapSide) * square;
        const float mapY = float(step % mesh.mapSide) * square;
        for (std::size_t row = 0; row <= mesh.rowsInStep; ++row) {
            // The last step may be shorter: its rows past the path's end lie on its end.
            const RiverPath::Point &point =
                    path.points[std::min(step * mesh.rowsInStep + row, spaces)];
            const std::array<float, 2> left{-point.way[1], point.way[0]};
            for (std::size_t column = 0; column <= squaresAcross; ++column) {
                const float share = float(column) / float(squaresAcross);
                // From intoBank past the left bank to intoBank past the right one.
                const float out = (point.left + intoBank)
                        - share * (point.left + point.right + 2 * intoBank);
                RiverMesh::Vertex vertex;
                vertex.place = {point.x + left[0] * out, point.level, point.z + left[1] * out};
                vertex.across = {share, float(step) + float(row) / float(mesh.rowsInStep)};
                vertex.mapPlace = {mapX + share * square,
                                   mapY + float(row) / float(mesh.rowsInStep) * square};
                vertex.way = point.way;
                mesh.vertices.push_back(vertex);
            }
        }
        for (std::size_t row = 0; row < mesh.rowsInStep; ++row) {
            if (step * mesh.rowsInStep + row >= spaces)
                break; // past the path's end
            for (std::size_t column = 0; column < squaresAcross; ++column) {
                const auto a = std::uint32_t(mesh.vertexOf(step, row, column));
                const auto b = std::uint32_t(mesh.vertexOf(step, row, column + 1));
                const auto c = std::uint32_t(mesh.vertexOf(step, row + 1, column));
                const auto d = std::uint32_t(mesh.vertexOf(step, row + 1, column + 1));
                for (const std::uint32_t corner : {a, c, b, b, c, d})
                    mesh.corners.push_back(corner);
            }
        }
    }
    return mesh;
}

} // namespace neweden

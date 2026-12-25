// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace neweden {

// Water that runs over the ground: a grid of cells, each with the depth of the water standing on
// it and the speed that water runs at. It finds its own banks, goes around what stands in its way,
// forks and comes together again, as the ground has it.
//
// The scheme is that of ComplexWaterSimulator.compute in unity-realtime-water-simulation (Jonas
// Wischeropp, MIT), cell for cell. That is mostly based on: A. Buttinger-Kreuzhuber, Z. Horváth,
// S. Noelle, G. Blöschl, J. Waser, "A fast second-order shallow water scheme on two-dimensional
// structured grids over abrupt topography", Advances in Water Resources 127 (CC BY),
// https://doi.org/10.1016/j.advwatres.2019.03.010. It differs in some things: water faster than
// the fastest allowed is only slowed, where the original takes some of it away as well; the grid's
// edge is a wall, which the original's water leaks through; dry cells have no foam, and it is made
// and spread by time, not by the step; its slopes are limited more; and cells can be refilled, or
// be outlets.
//
// RiverWater runs the same scheme on the GPU.
class ShallowWater
{
public:
    struct Cell
    {
        float depth = 0; // metres of water on the ground
        std::array<float, 2> speed{}; // metres a second, along the grid's columns and its rows
        float foam = 0; // 0 for none; it's carried along, and fades
    };

    struct Settings
    {
        float gravity = 9.81f;
        float roughness = 0.13f; // Manning's, of the bed: it holds back shallow, fast water most
        float fastest = 10; // metres a second
        float foamSpreads = 1.5f; // square metres a second
        float foamFromPressing = 0.75f; // a second, where water is pressed together or pulled apart
        float foamFromSteepness = 0.75f; // a second, where its surface is steep
        // A second, where shallow water runs up its bed by all of its depth in a second.
        float foamFromRising = 3;
        // A second, where a metre of water a second falls into a cell. It goes by the square root of
        // that: four times the water makes twice the foam, so that small falls have some too.
        float foamFromPouring = 0.042f;
        float foamFades = 0.035f; // of it, a second: it drifts a long way down even a slow river
        float refill = 0.2f; // of the way to its level that a refilled cell goes a second
        // Metres a second that water leaves at, into an outlet. The surface of a river some metres
        // deep goes down by about 1 cm a metre on its way there with this.
        float leaves = 0.9f;
    };

    // The level to hold a cell at that is an outlet: a dry cell that the water beside it runs out
    // into at Settings::leaves. Into a cell that is only empty it would race, as over the edge of a
    // table, and be drawn down to a part of its depth for a long way back.
    static constexpr float Outlet = -std::numeric_limits<float>::infinity();

    // A grid of columns by rows cells, each cellSize metres wide, with the ground's height in each,
    // row by row. It starts dry.
    ShallowWater(std::uint32_t columns, std::uint32_t rows, float cellSize,
                 std::vector<float> ground);

    std::uint32_t columns() const { return m_columns; }
    std::uint32_t rows() const { return m_rows; }
    float cellSize() const { return m_cellSize; }
    Settings &settings() { return m_settings; }

    const Cell &cell(std::uint32_t column, std::uint32_t row) const
    {
        return m_cells[index(column, row)];
    }
    float groundAt(std::uint32_t column, std::uint32_t row) const
    {
        return m_ground[index(column, row)];
    }
    // The height of the water's surface there; the ground's where it's dry.
    float levelAt(std::uint32_t column, std::uint32_t row) const
    {
        return m_ground[index(column, row)] + m_cells[index(column, row)].depth;
    }
    static bool isDry(float depth) { return depth < DryDepth; }

    // Puts still water on a cell, up to a level; none if the ground is higher.
    void fill(std::uint32_t column, std::uint32_t row, float level);
    // Keeps a cell's water at a level from now on: a lake that feeds a river, which doesn't run dry,
    // or where a river leaves the grid, if the level is the ground's or lower. It runs only as the
    // free water beside it does.
    void hold(std::uint32_t column, std::uint32_t row, float level);
    // Lets a held cell run free again.
    void release(std::uint32_t column, std::uint32_t row);
    // Draws a cell's water towards a level while it runs free, by Settings::refill of what it lacks
    // or has too much of a second: a lake that other water keeps full, whose waves calm down. For a
    // river it only adds: then as much runs on past a rise in the bed as came to it, backed up in
    // front of it as high as that takes. That water must have somewhere to leave.
    void refill(std::uint32_t column, std::uint32_t row, float level, bool onlyAdds = false);
    // Lets water fall into a cell from now on, so many metres of it a second. It foams there.
    void pour(std::uint32_t column, std::uint32_t row, float rate);

    // Runs the water on by one step of some seconds. A step must not be longer than longestStep().
    void step(float seconds);
    // The longest step, in seconds, that the water as it is now can take without breaking up: the
    // less the smaller the cells and the deeper and faster the water.
    float longestStep() const;
    // Runs the water on by some seconds, in as many steps as that takes.
    void run(float seconds);

    double volume() const; // cubic metres of water on the grid

private:
    static constexpr float DryDepth = 0.001f; // metres below which a cell counts as dry

    // What a cell's water is taken to be at each of its four sides: left, right, down and up,
    // which are the lower column, the higher one, the lower row and the higher one.
    struct Sides
    {
        std::array<std::array<float, 2>, 4> speed{};
        std::array<float, 4> depth{};
        std::array<float, 4> level{};
        std::array<float, 4> bed{};
    };

    std::size_t index(std::uint32_t column, std::uint32_t row) const
    {
        return std::size_t(row) * m_columns + column;
    }
    void findSides(std::uint32_t column, std::uint32_t row, float seconds);
    std::array<float, 3> change(std::uint32_t column, std::uint32_t row) const;
    std::array<float, 2> heldSpeed(std::uint32_t column, std::uint32_t row, float depth) const;

    std::uint32_t m_columns;
    std::uint32_t m_rows;
    float m_cellSize;
    Settings m_settings;
    std::vector<float> m_ground;
    std::vector<Cell> m_cells;
    std::vector<Cell> m_next;
    std::vector<Sides> m_sides;
    std::vector<float> m_held; // the level each cell is held at; NaN where it runs free
    std::vector<float> m_refilled; // the level each cell is refilled to; NaN where it isn't
    std::vector<char> m_onlyAdds; // whether that only adds water
    std::vector<float> m_poured; // metres of water that fall into each cell a second
};

} // namespace neweden

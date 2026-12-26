// SPDX-License-Identifier: GPL-3.0-only
#include "shallow_water.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace neweden {

namespace {

// Theta of the slope limiter. With the original's 1.3, small waves grow by themselves in deep water.
constexpr float Steepness = 1;
constexpr float MostFoam = 10;
constexpr float Unbroken = 0.12f; // foam a second that water would make but for not breaking up yet
constexpr float Smooth = 0.02f; // of its depth a second that water can run up its bed and not break
constexpr float MostRise = 1; // of its depth a second that counts, or films would be all foam
constexpr float Shallowest = 0.1f; // metres that water counts as deep at least, for that
constexpr float Unmoved = 2.5f; // metres of depth from which what the bed does isn't seen on top
constexpr float MostSpread = 0.2f; // of the difference to a neighbour, a step, or it would swing
constexpr float StepShare = 0.25f; // of what a wave crosses a cell in, that a step may take
constexpr float Free = std::numeric_limits<float>::quiet_NaN();
enum Side : std::size_t { Left, Right, Down, Up };

float sq(float x)
{
    return x * x;
}

int signOf(float x)
{
    return (x > 0) - (x < 0);
}

// The least of three slopes if all rise, the least steep if all fall, and none if they disagree.
float minmod(float a, float b, float c)
{
    const int sum = signOf(a) + signOf(b) + signOf(c);
    if (sum == 3)
        return std::min(a, std::min(b, c));
    if (sum == -3)
        return std::max(a, std::max(b, c));
    return 0;
}

using Four = std::array<float, 4>; // depth, speed along columns, speed along rows, level
enum : std::size_t { Depth, SpeedX, SpeedY, Level };

Four slopes(const Four &lower, const Four &here, const Four &higher, float perMetre)
{
    Four result;
    for (std::size_t i = 0; i < 4; ++i)
        result[i] = minmod(Steepness * (here[i] - lower[i]), 0.5f * (higher[i] - lower[i]),
                           Steepness * (higher[i] - here[i]))
                * perMetre;
    return result;
}

using Three = std::array<float, 3>; // depth, and the two speeds or the two flows

// What flows across a side between the water on its lower side and that on its higher one, along
// an axis (0 for columns, 1 for rows): the HLL flux.
Three flowAcross(const Three &lower, const Three &higher, std::size_t axis, float gravity)
{
    const float lowerRoot = std::sqrt(gravity * lower[0]);
    const float higherRoot = std::sqrt(gravity * higher[0]);
    const float slowest =
            std::min(std::min(lower[1 + axis] - lowerRoot, higher[1 + axis] - higherRoot), 0.0f);
    const float fastest =
            std::max(std::max(lower[1 + axis] + lowerRoot, higher[1 + axis] + higherRoot), 0.0f);
    if (slowest == fastest)
        return {0, 0, 0};
    const auto flow = [axis, gravity](const Three &water) {
        const float depth = water[0];
        const float across = water[1 + axis];
        const float along = water[2 - axis];
        Three result;
        result[0] = depth * across;
        result[1 + axis] = depth * sq(across) + 0.5f * gravity * sq(depth);
        result[2 - axis] = depth * across * along;
        return result;
    };
    const Three lowerFlow = flow(lower), higherFlow = flow(higher);
    const Three lowerAmount{lower[0], lower[1] * lower[0], lower[2] * lower[0]};
    const Three higherAmount{higher[0], higher[1] * higher[0], higher[2] * higher[0]};
    Three result;
    for (std::size_t i = 0; i < 3; ++i)
        result[i] = (fastest * lowerFlow[i] - slowest * higherFlow[i]
                     + fastest * slowest * (higherAmount[i] - lowerAmount[i]))
                / (fastest - slowest);
    return result;
}

} // namespace

ShallowWater::ShallowWater(std::uint32_t columns, std::uint32_t rows, float cellSize,
                           std::vector<float> ground)
    : m_columns(columns), m_rows(rows), m_cellSize(cellSize), m_ground(std::move(ground))
{
    m_ground.resize(std::size_t(columns) * rows, 0);
    m_cells.resize(m_ground.size());
    m_next.resize(m_ground.size());
    m_sides.resize(m_ground.size());
    m_held.assign(m_ground.size(), Free);
    m_refilled.assign(m_ground.size(), Free);
    m_onlyAdds.assign(m_ground.size(), 0);
    m_ways.resize(m_ground.size());
    m_speeds.assign(m_ground.size(), 0);
    m_poured.assign(m_ground.size(), 0);
    m_striking.assign(m_ground.size(), 0);
    m_obstructed.assign(m_ground.size(), 0);
}

void ShallowWater::fill(std::uint32_t column, std::uint32_t row, float level)
{
    m_cells[index(column, row)] = {std::max(level - m_ground[index(column, row)], 0.0f), {}, 0};
}

void ShallowWater::hold(std::uint32_t column, std::uint32_t row, float level)
{
    m_held[index(column, row)] = level;
    fill(column, row, level);
}

void ShallowWater::release(std::uint32_t column, std::uint32_t row)
{
    m_held[index(column, row)] = Free;
}

void ShallowWater::refill(std::uint32_t column, std::uint32_t row, float level, bool onlyAdds)
{
    m_refilled[index(column, row)] = level;
    m_onlyAdds[index(column, row)] = onlyAdds;
}

void ShallowWater::lead(std::uint32_t column, std::uint32_t row, std::array<float, 2> way, float speed)
{
    m_ways[index(column, row)] = way;
    m_speeds[index(column, row)] = speed;
}

void ShallowWater::pour(std::uint32_t column, std::uint32_t row, float rate, float striking)
{
    m_poured[index(column, row)] = rate;
    m_striking[index(column, row)] = striking;
}

void ShallowWater::obstruct(std::uint32_t column, std::uint32_t row, float share)
{
    m_obstructed[index(column, row)] = share;
}

double ShallowWater::volume() const
{
    double depths = 0;
    for (const Cell &cell : m_cells)
        depths += cell.depth;
    return depths * double(m_cellSize) * double(m_cellSize);
}

float ShallowWater::longestStep() const
{
    float fastest = 0;
    for (const Cell &cell : m_cells) {
        if (isDry(cell.depth))
            continue;
        fastest = std::max(fastest, std::max(std::abs(cell.speed[0]), std::abs(cell.speed[1]))
                                            + std::sqrt(m_settings.gravity * cell.depth));
    }
    return fastest > 0 ? StepShare * m_cellSize / fastest : std::numeric_limits<float>::infinity();
}

void ShallowWater::run(float seconds)
{
    while (seconds > 0) {
        const float taken = std::min(seconds, longestStep());
        step(taken);
        seconds -= taken;
    }
}

// The cell's water at its four sides, from how it changes towards its neighbours; and its foam,
// carried along with the water.
void ShallowWater::findSides(std::uint32_t column, std::uint32_t row, float seconds)
{
    const std::uint32_t higherColumn = std::min(column + 1, m_columns - 1);
    const std::uint32_t lowerColumn = column > 0 ? column - 1 : 0;
    const std::uint32_t higherRow = std::min(row + 1, m_rows - 1);
    const std::uint32_t lowerRow = row > 0 ? row - 1 : 0;
    const auto waterAt = [this](std::uint32_t c, std::uint32_t r) {
        const Cell &cell = m_cells[index(c, r)];
        return Four{cell.depth, cell.speed[0], cell.speed[1], cell.depth + m_ground[index(c, r)]};
    };
    const Four here = waterAt(column, row);
    // Towards an outlet the water goes on as it is, not down to the empty cell there.
    const auto beside = [&](std::uint32_t c, std::uint32_t r) {
        return m_held[index(c, r)] == Outlet ? here : waterAt(c, r);
    };
    const Four left = beside(lowerColumn, row), right = beside(higherColumn, row);
    const Four down = beside(column, lowerRow), up = beside(column, higherRow);

    const float perMetre = 1 / m_cellSize;
    Four alongColumns = slopes(left, here, right, perMetre);
    Four alongRows = slopes(down, here, up, perMetre);
    Four halfColumn, halfRow; // what it changes by over half a cell
    for (std::size_t i = 0; i < 4; ++i) {
        halfColumn[i] = 0.5f * m_cellSize * alongColumns[i];
        halfRow[i] = 0.5f * m_cellSize * alongRows[i];
    }

    Sides sides;
    sides.depth = {here[Depth] - halfColumn[Depth], here[Depth] + halfColumn[Depth],
                   here[Depth] - halfRow[Depth], here[Depth] + halfRow[Depth]};
    sides.level = {here[Level] - halfColumn[Level], here[Level] + halfColumn[Level],
                   here[Level] - halfRow[Level], here[Level] + halfRow[Level]};
    if (!isDry(here[Depth])) {
        const auto speedAt = [&here](float share, const Four &half, float sign) {
            return std::array<float, 2>{here[SpeedX] + sign * share * half[SpeedX],
                                        here[SpeedY] + sign * share * half[SpeedY]};
        };
        sides.speed[Left] = speedAt(sides.depth[Right] / here[Depth], halfColumn, -1);
        sides.speed[Right] = speedAt(sides.depth[Left] / here[Depth], halfColumn, 1);
        sides.speed[Down] = speedAt(sides.depth[Up] / here[Depth], halfRow, -1);
        sides.speed[Up] = speedAt(sides.depth[Down] / here[Depth], halfRow, 1);
    }
    for (std::size_t side = 0; side < 4; ++side)
        sides.bed[side] = sides.level[side] - sides.depth[side];
    const float bed = 0.25f * (sides.bed[Left] + sides.bed[Right] + sides.bed[Down] + sides.bed[Up]);

    // A cell that is only partly under water: its surface can't be steeper than its bed is.
    if (sides.bed[Left] > left[Level] || sides.bed[Right] > right[Level]) {
        const float bedSlope = minmod(Steepness * (bed - sides.bed[Left]),
                                      0.5f * (sides.bed[Right] - sides.bed[Left]),
                                      Steepness * (sides.bed[Right] - bed))
                * perMetre;
        if (std::abs(alongColumns[Level]) > std::abs(bedSlope)) {
            alongColumns[Level] = alongColumns[Depth] + bedSlope;
            halfColumn[Level] = 0.5f * m_cellSize * alongColumns[Level];
            sides.level[Left] = here[Level] - halfColumn[Level];
            sides.level[Right] = here[Level] + halfColumn[Level];
        }
    }
    if (sides.bed[Down] > down[Level] || sides.bed[Up] > up[Level]) {
        const float bedSlope = minmod(Steepness * (bed - sides.bed[Down]),
                                      0.5f * (sides.bed[Up] - sides.bed[Down]),
                                      Steepness * (sides.bed[Up] - bed))
                * perMetre;
        if (std::abs(alongRows[Level]) > std::abs(bedSlope)) {
            alongRows[Level] = alongRows[Depth] + bedSlope;
            halfRow[Level] = 0.5f * m_cellSize * alongRows[Level];
            sides.level[Down] = here[Level] - halfRow[Level];
            sides.level[Up] = here[Level] + halfRow[Level];
        }
    }
    m_sides[index(column, row)] = sides;

    // Its foam is what the water brings from where it came from, and what is made here: where
    // the water is pressed together or pulled apart, where its surface is steep, where it runs up a
    // rock or a hill that comes near its surface, where it strikes something thin that stands in it,
    // and where water falls into it. Water that runs
    // all but evenly doesn't break up, and makes none: as foam lasts long, it would gather there. It
    // spreads to its neighbours, and fades. A dry cell has none: the films left on it run fast, and
    // would foam all along the banks. (The original foams there.)
    float &foam = m_next[index(column, row)].foam;
    foam = 0;
    if (isDry(here[Depth]))
        return;
    const float fromColumn = std::clamp(float(column) - here[SpeedX] * perMetre * seconds, 0.0f,
                                        float(m_columns - 1));
    const float fromRow = std::clamp(float(row) - here[SpeedY] * perMetre * seconds, 0.0f,
                                     float(m_rows - 1));
    const auto firstColumn = std::uint32_t(fromColumn), firstRow = std::uint32_t(fromRow);
    const std::uint32_t nextColumn = std::min(firstColumn + 1, m_columns - 1);
    const std::uint32_t nextRow = std::min(firstRow + 1, m_rows - 1);
    const float shareColumn = fromColumn - float(firstColumn), shareRow = fromRow - float(firstRow);
    const auto foamAt = [this](std::uint32_t c, std::uint32_t r) { return m_cells[index(c, r)].foam; };
    const float brought =
            std::lerp(std::lerp(foamAt(firstColumn, firstRow), foamAt(nextColumn, firstRow),
                                shareColumn),
                      std::lerp(foamAt(firstColumn, nextRow), foamAt(nextColumn, nextRow),
                                shareColumn),
                      shareRow);
    const float breaking =
            m_settings.foamFromPressing * std::hypot(alongColumns[SpeedX], alongRows[SpeedY])
            + m_settings.foamFromSteepness * std::hypot(alongColumns[Level], alongRows[Level])
            - Unbroken;
    // How fast the bed rises under the current, up to the water's surface.
    const auto bedAt = [this, &here](std::uint32_t c, std::uint32_t r) {
        return std::min(m_ground[index(c, r)], here[Level]);
    };
    const float rises = 0.5f * perMetre
            * (here[SpeedX] * (bedAt(higherColumn, row) - bedAt(lowerColumn, row))
               + here[SpeedY] * (bedAt(column, higherRow) - bedAt(column, lowerRow)));
    const float runsUp = std::min(rises / std::max(here[Depth], Shallowest), MostRise) - Smooth;
    const std::size_t cell = index(column, row);
    const bool isLake = !std::isnan(m_refilled[cell]) && !m_onlyAdds[cell]; // it only drifts
    const float shoals =
            isLake ? 0 : std::max(runsUp, 0.0f) * std::max(1 - here[Depth] / Unmoved, 0.0f);
    const float strikes = m_obstructed[index(column, row)] * (sq(here[SpeedX]) + sq(here[SpeedY]));
    float made = brought
            + seconds
                    * (std::max(breaking, 0.0f) + m_settings.foamFromRising * shoals
                       + m_settings.foamFromStriking * strikes
                       + m_settings.foamFromPouring * std::sqrt(m_striking[index(column, row)]));
    made += std::min(m_settings.foamSpreads * seconds * perMetre * perMetre, MostSpread)
            * (foamAt(lowerColumn, row) + foamAt(higherColumn, row) + foamAt(column, lowerRow)
               + foamAt(column, higherRow) - 4 * foamAt(column, row));
    made -= m_settings.foamFades * made * seconds;
    foam = std::clamp(made, 0.0f, MostFoam);
}

// How fast a cell's depth and its two flows change: what flows in and out across its four
// sides, and what the slope of its bed does.
std::array<float, 3> ShallowWater::change(std::uint32_t column, std::uint32_t row) const
{
    const Sides &here = m_sides[index(column, row)];
    // The grid's edge is a wall: beyond it the water is the cell's own in a mirror, coming back
    // as fast as it goes out, so that nothing flows across. (The original has the cell itself
    // there, through which water comes and goes.) An outlet is the same, but for the speed halfway
    // between the two, which is what the water leaves at: no faster than a wave runs in it, or
    // shallow water would be torn away.
    const auto beyond = [&](bool isInside, std::size_t beside, Side side, Side other) {
        const bool isOutlet = isInside && m_held[beside] == Outlet;
        if (isInside && !isOutlet)
            return m_sides[beside];
        Sides mirrored = here;
        std::swap(mirrored.speed[side], mirrored.speed[other]);
        std::swap(mirrored.depth[side], mirrored.depth[other]);
        std::swap(mirrored.level[side], mirrored.level[other]);
        std::swap(mirrored.bed[side], mirrored.bed[other]);
        const float wave = std::sqrt(m_settings.gravity * std::max(here.depth[side], 0.0f));
        const float stated = isOutlet && m_speeds[beside] > 0 ? m_speeds[beside] : m_settings.leaves;
        const float leaves = isOutlet ? std::min(stated, wave) : 0.0f;
        const std::size_t axis = side == Left || side == Right ? 0 : 1;
        const float outwards = side == Right || side == Up ? 1.0f : -1.0f;
        for (std::array<float, 2> &speed : mirrored.speed)
            speed[axis] = 2 * outwards * leaves - speed[axis];
        return mirrored;
    };
    const std::size_t i = index(column, row);
    const Sides left = beyond(column > 0, i - 1, Left, Right);
    const Sides right = beyond(column + 1 < m_columns, i + 1, Right, Left);
    const Sides down = beyond(row > 0, i - m_columns, Down, Up);
    const Sides up = beyond(row + 1 < m_rows, i + m_columns, Up, Down);

    // The bed at each side, between this cell and its neighbour there, and the depths over it.
    const float bedLeft = std::min(std::max(here.bed[Left], left.bed[Right]),
                                   std::min(here.level[Left], left.level[Right]));
    const float bedRight = std::min(std::max(here.bed[Right], right.bed[Left]),
                                    std::min(here.level[Right], right.level[Left]));
    const float bedDown = std::min(std::max(here.bed[Down], down.bed[Up]),
                                   std::min(here.level[Down], down.level[Up]));
    const float bedUp = std::min(std::max(here.bed[Up], up.bed[Down]),
                                 std::min(here.level[Up], up.level[Down]));
    const float leftHigher = std::min(here.level[Left] - bedLeft, here.depth[Left]);
    const float leftLower = std::min(left.level[Right] - bedLeft, left.depth[Right]);
    const float rightHigher = std::min(right.level[Left] - bedRight, right.depth[Left]);
    const float rightLower = std::min(here.level[Right] - bedRight, here.depth[Right]);
    const float downHigher = std::min(here.level[Down] - bedDown, here.depth[Down]);
    const float downLower = std::min(down.level[Up] - bedDown, down.depth[Up]);
    const float upHigher = std::min(up.level[Down] - bedUp, up.depth[Down]);
    const float upLower = std::min(here.level[Up] - bedUp, here.depth[Up]);

    // No less than no water: over a bed that rises above a cell's surface the depth would be
    // negative, and its wave's speed no number.
    const auto water = [](float depth, const std::array<float, 2> &speed) {
        return Three{std::max(depth, 0.0f), speed[0], speed[1]};
    };
    const float gravity = m_settings.gravity;
    const Three acrossRight = flowAcross(water(rightLower, here.speed[Right]),
                                         water(rightHigher, right.speed[Left]), 0, gravity);
    const Three acrossLeft = flowAcross(water(leftLower, left.speed[Right]),
                                        water(leftHigher, here.speed[Left]), 0, gravity);
    const Three acrossUp = flowAcross(water(upLower, here.speed[Up]),
                                      water(upHigher, up.speed[Down]), 1, gravity);
    const Three acrossDown = flowAcross(water(downLower, down.speed[Up]),
                                        water(downHigher, here.speed[Down]), 1, gravity);

    const float depth = 0.25f * (leftHigher + rightLower + downHigher + upLower);
    const float bed = 0.25f * (bedLeft + bedRight + bedDown + bedUp);
    const float perMetre = 1 / m_cellSize;
    const float push = -gravity * perMetre * 0.5f;
    const float fromBedX = push * ((depth + leftHigher) * (bed - bedLeft)
                                   + (depth + rightLower) * (bedRight - bed));
    const float fromBedY = push * ((depth + downHigher) * (bed - bedDown)
                                   + (depth + upLower) * (bedUp - bed));
    const Three fromBed{0, fromBedX, fromBedY};
    Three result;
    for (std::size_t i = 0; i < 3; ++i)
        result[i] = fromBed[i] - (acrossRight[i] - acrossLeft[i]) * perMetre
                - (acrossUp[i] - acrossDown[i]) * perMetre;
    return result;
}

// The speed of a held cell's water: what flows in the free cells beside it goes on through it. If
// it stood still, the water there would have to be dragged off, and its level would drop in a step.
std::array<float, 2> ShallowWater::heldSpeed(std::uint32_t column, std::uint32_t row, float depth) const
{
    std::array<float, 2> speed{};
    if (isDry(depth))
        return speed;
    int count = 0;
    const auto add = [&](std::size_t beside) {
        const Cell &cell = m_cells[beside];
        if (!std::isnan(m_held[beside]) || isDry(cell.depth))
            return;
        const float share = cell.depth / std::max(cell.depth, depth);
        speed[0] += cell.speed[0] * share;
        speed[1] += cell.speed[1] * share;
        ++count;
    };
    if (column > 0)
        add(index(column - 1, row));
    if (column + 1 < m_columns)
        add(index(column + 1, row));
    if (row > 0)
        add(index(column, row - 1));
    if (row + 1 < m_rows)
        add(index(column, row + 1));
    if (count > 0)
        speed = {speed[0] / float(count), speed[1] / float(count)};
    return speed;
}

void ShallowWater::step(float seconds)
{
    for (std::uint32_t row = 0; row < m_rows; ++row) {
        for (std::uint32_t column = 0; column < m_columns; ++column)
            findSides(column, row, seconds);
    }
    for (std::uint32_t row = 0; row < m_rows; ++row) {
        for (std::uint32_t column = 0; column < m_columns; ++column) {
            const std::size_t i = index(column, row);
            Cell &next = m_next[i];
            if (!std::isnan(m_held[i])) {
                const float depth = std::max(m_held[i] - m_ground[i], 0.0f);
                next = {depth, heldSpeed(column, row, depth), 0};
                continue;
            }
            const Cell &now = m_cells[i];
            const Three rate = change(column, row);
            // The bed holds the water back, the more the shallower and faster it is; taken into
            // account at the step's end, so that it can't turn the water around.
            const float held = isDry(now.depth)
                    ? 0.0f
                    : m_settings.gravity * sq(m_settings.roughness)
                              * std::pow(now.depth, -4.0f / 3.0f)
                              * std::hypot(now.speed[0], now.speed[1]);
            const float depth = std::max(now.depth + seconds * rate[0], 0.0f);
            next.depth = depth;
            // What refills it runs along with the water that is there.
            if (!std::isnan(m_refilled[i])) {
                const float full = std::max(m_refilled[i] - m_ground[i], 0.0f);
                const float most = full + m_settings.backsUp;
                const bool isOver = m_onlyAdds[i] && depth > most;
                const float share = seconds * (isOver ? m_settings.drains : m_settings.refill);
                if (full > depth || !m_onlyAdds[i] || isOver)
                    next.depth = (depth + share * (isOver ? most : full)) / (1 + share);
            }
            next.depth += seconds * m_poured[i];
            if (depth <= 0) {
                next.speed = {};
                next.foam = 0;
                continue;
            }
            for (std::size_t axis = 0; axis < 2; ++axis)
                next.speed[axis] = (now.depth * now.speed[axis] + seconds * rate[1 + axis])
                        / (1 + seconds * held) / depth;
            // On along the river's course, where nothing else has it run: the deeper, the more.
            const std::array<float, 2> &way = m_ways[i];
            const float runsAt = m_speeds[i] > 0 ? m_speeds[i] : m_settings.runsAt;
            const float lacks = std::max(runsAt * std::hypot(way[0], way[1])
                                                 - next.speed[0] * way[0] - next.speed[1] * way[1],
                                         0.0f);
            const float gains = seconds * m_settings.hurries * std::min(depth, 1.0f);
            for (std::size_t axis = 0; axis < 2; ++axis)
                next.speed[axis] += way[axis] * lacks * gains / (1 + gains);
            // Only slowed, with all of its water kept.
            const float speed = std::hypot(next.speed[0], next.speed[1]);
            if (speed > m_settings.fastest) {
                next.speed[0] *= m_settings.fastest / speed;
                next.speed[1] *= m_settings.fastest / speed;
            }
        }
    }
    m_cells.swap(m_next);
}

} // namespace neweden

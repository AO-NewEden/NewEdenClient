// SPDX-License-Identifier: GPL-3.0-only
#include "fall_stream.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace neweden {

namespace {

constexpr float None = std::numeric_limits<float>::quiet_NaN();
constexpr float Margin = 6; // metres that the water may stray beside the game's fall
constexpr float Beyond = 10; // metres that it may run on beyond its end
constexpr float MostSteps = 200; // along or across; the steps get longer for huge falls
constexpr float LongestStep = 3; // metres
constexpr float Level = 2.5f; // metres to each side in which the water evens out
constexpr float Spread = 2; // metres that it can spread to each side in one step
constexpr float LeastDepth = 0.45f; // metres, in the lowest part of the channel
constexpr float MostDepth = 3;
constexpr float DepthStep = 0.15f;
constexpr float Narrowing = 0.5f; // how much of the lip's width it needs, at least
constexpr float LeastWidth = 3; // metres
constexpr float Gathering = 9; // metres below the lip in which it narrows
constexpr float SheetDepth = 0.5f; // metres, of the sheet that comes over all of the lip
constexpr float SheetSink = 0.7f; // metres that it has sunk into the banks when it has gathered
constexpr float Rim = 0.9f; // metres that its edge bends down where there is no bank
constexpr float Film = 0.15f; // metres, over a rock in its way
constexpr float Gravity = 1.1f; // metres that it falls more in each metre than in the last one

class StreamFinder
{
public:
    StreamFinder(const PlayfieldGround &ground, const FallCourse &course) : m_course(course)
    {
        const float length = course.end - course.begin;
        const float width = course.right - course.left + 2 * Margin;
        m_stream.way = course.way;
        m_stream.begin = course.begin;
        m_stream.left = course.left - Margin;
        m_stream.step = std::clamp(std::max(width, length) / MostSteps, 1.0f, LongestStep);
        m_stream.rows = std::size_t(std::ceil((length + Beyond) / m_stream.step)) + 1;
        m_stream.columns = std::size_t(std::ceil(width / m_stream.step)) + 1;
        m_stream.heights.assign(m_stream.rows * m_stream.columns, None);
        m_stream.wet.assign(m_stream.heights.size(), 0);
        m_stream.landing = course.end;
        m_bed.reserve(m_stream.heights.size());
        for (std::size_t row = 0; row < m_stream.rows; ++row) {
            for (std::size_t column = 0; column < m_stream.columns; ++column) {
                const auto [x, z] = m_stream.placeOf(row, column);
                m_bed.push_back(groundHeightAt(ground, x, z));
            }
        }
    }

    std::optional<FallStream> find()
    {
        // The game's lip often reaches beyond a ridge. The water comes from where it's lowest.
        const auto isLip = [&](std::size_t column) {
            const float across = m_stream.left + float(column) * m_stream.step;
            return across >= m_course.lipLeft && across <= m_course.lipRight
                    && m_bed[m_stream.index(0, column)] < m_course.top;
        };
        std::optional<std::size_t> lowest;
        for (std::size_t column = 0; column < m_stream.columns; ++column) {
            if (isLip(column) && (!lowest || m_bed[column] < m_bed[*lowest]))
                lowest = column;
        }
        if (!lowest)
            return std::nullopt;
        std::size_t first = *lowest;
        std::size_t last = *lowest;
        while (first > 0 && isLip(first - 1))
            --first;
        while (last + 1 < m_stream.columns && isLip(last + 1))
            ++last;
        for (std::size_t column = first; column <= last; ++column) {
            m_stream.heights[m_stream.index(0, column)] = m_course.top;
            m_stream.wet[m_stream.index(0, column)] = 1;
        }
        const std::size_t lip = last - first + 1;
        m_firstLip = first;
        m_lastLip = last;
        m_lipWidth = float(lip) * m_stream.step;
        m_width = std::max(m_lipWidth * Narrowing, LeastWidth);

        m_drops.assign(m_stream.columns, 0);
        bool hasLanded = false;
        for (std::size_t row = 1; row < m_stream.rows; ++row) {
            run(row);
            const auto wet = m_stream.wet.begin() + std::ptrdiff_t(m_stream.index(row, 0));
            const bool isOver = std::none_of(wet, wet + std::ptrdiff_t(m_stream.columns),
                                             [](char is) { return is != 0; });
            if (!hasLanded && (isOver || isLevel(row))) {
                hasLanded = true;
                m_stream.landing = m_stream.begin + float(row) * m_stream.step;
            }
            const bool isAtEnd = m_stream.begin + float(row) * m_stream.step >= m_course.end;
            if (isOver || (hasLanded && isAtEnd)) {
                m_stream.rows = row + 1;
                m_stream.heights.resize(m_stream.rows * m_stream.columns);
                m_stream.wet.resize(m_stream.heights.size());
                break;
            }
        }
        addShores();
        even();
        return std::move(m_stream);
    }

private:
    std::size_t reach(float metres) const { return std::size_t(std::ceil(metres / m_stream.step)); }

    // Calls back with every column at most this many metres to the side.
    template<typename Visit>
    void forNear(std::size_t column, float metres, const Visit &visit) const
    {
        const std::size_t far = reach(metres);
        const std::size_t last = std::min(column + far, m_stream.columns - 1);
        for (std::size_t c = column > far ? column - far : 0; c <= last; ++c)
            visit(c);
    }

    // Lets the water run on from the row above.
    void run(std::size_t row)
    {
        const std::size_t columns = m_stream.columns;
        const auto above = [&](std::size_t c) { return m_stream.index(row - 1, c); };
        // Where it can get to, and how high at most.
        std::vector<float> highest(columns, None);
        for (std::size_t c = 0; c < columns; ++c) {
            forNear(c, Spread, [&](std::size_t other) {
                if (m_stream.wet[above(other)])
                    highest[c] = std::fmax(highest[c], m_stream.heights[above(other)]);
            });
        }
        const std::vector<float> base = channel(row, highest);

        // As deep as it has to be for its width, which changes slowly. It comes over all of the lip,
        // and gathers from there.
        const float part = std::min(float(row) * m_stream.step / Gathering, 1.0f);
        const float gathered = part * part * (3 - 2 * part);
        const float least = std::lerp(m_lipWidth, m_width, gathered);
        const float sheet = std::lerp(SheetDepth, -SheetSink, gathered);
        float depth = LeastDepth;
        for (; depth < MostDepth; depth += DepthStep) {
            float width = 0;
            for (std::size_t c = 0; c < columns; ++c) {
                if (std::min(base[c] + depth, highest[c]) > m_bed[m_stream.index(row, c)])
                    width += m_stream.step;
            }
            if (width >= least)
                break;
        }
        m_depth = row == 1 ? depth : std::lerp(m_depth, depth, 0.4f);

        const float gravity = std::max(Gravity, 2.4f * (m_course.top - m_course.foot)
                                                        / std::pow(m_course.end - m_course.begin, 2.0f))
                * m_stream.step * m_stream.step;
        std::vector<float> drops(columns, 0);
        bool isDry = true;
        for (std::size_t c = 0; c < columns; ++c) {
            const std::size_t i = m_stream.index(row, c);
            if (std::isnan(highest[c]))
                continue;
            float height = base[c] + m_depth;
            if (c >= m_firstLip && c <= m_lastLip)
                height = std::max(height, m_bed[i] + sheet);
            height = std::min(height, highest[c]);
            const bool goesOn = m_stream.wet[above(c)];
            const float last = m_stream.heights[above(c)];
            if (goesOn) // it can't fall any faster
                height = std::max(height, last - m_drops[c] - gravity);
            if (height < m_course.foot) {
                // At its pool's level it only goes on straight, and not out into the air.
                if (!goesOn || m_bed[i] < m_course.foot - MostDepth)
                    continue;
                height = m_course.foot;
            }
            if (height <= m_bed[i])
                continue;
            drops[c] = goesOn ? std::max(last - height, 0.0f) : 0;
            m_stream.heights[i] = height;
            m_stream.wet[i] = 1;
            isDry = false;
        }
        if (isDry) { // a rock across all of it: over that
            for (std::size_t c = 0; c < columns; ++c) {
                const std::size_t i = m_stream.index(row, c);
                if (!m_stream.wet[above(c)] || m_bed[i] < m_course.foot)
                    continue;
                m_stream.heights[i] = m_bed[i] + Film;
                m_stream.wet[i] = 1;
            }
        }
        m_drops = std::move(drops);
    }

    // The lowest ground near every column that the water gets to, evened out.
    std::vector<float> channel(std::size_t row, const std::vector<float> &highest) const
    {
        std::vector<float> lowest(m_stream.columns, None);
        std::vector<float> result(m_stream.columns, None);
        for (std::size_t c = 0; c < m_stream.columns; ++c) {
            if (std::isnan(highest[c]))
                continue;
            forNear(c, Level, [&](std::size_t other) {
                if (!std::isnan(highest[other]))
                    lowest[c] = std::fmin(lowest[c], m_bed[m_stream.index(row, other)]);
            });
        }
        for (std::size_t c = 0; c < m_stream.columns; ++c) {
            if (std::isnan(lowest[c]))
                continue;
            float sum = 0;
            float count = 0;
            forNear(c, Level, [&](std::size_t other) {
                if (std::isnan(lowest[other]))
                    return;
                sum += lowest[other];
                ++count;
            });
            result[c] = sum / count;
        }
        return result;
    }

    bool isLevel(std::size_t row) const
    {
        std::size_t wet = 0;
        std::size_t level = 0;
        for (std::size_t c = 0; c < m_stream.columns; ++c) {
            const std::size_t i = m_stream.index(row, c);
            wet += m_stream.wet[i] != 0;
            level += m_stream.wet[i] && m_stream.heights[i] < m_course.foot + 0.05f;
        }
        return wet > 0 && level * 2 > wet;
    }

    // Calls back with every neighbour that has a height, and this place itself.
    template<typename Visit>
    void forAround(std::size_t row, std::size_t column, const Visit &visit) const
    {
        for (std::size_t r = row > 0 ? row - 1 : 0; r <= std::min(row + 1, m_stream.rows - 1); ++r) {
            forNear(column, m_stream.step, [&](std::size_t c) {
                if (!std::isnan(m_stream.heights[m_stream.index(r, c)]))
                    visit(m_stream.index(r, c));
            });
        }
    }

    // Goes on with the water's height one step into the banks.
    void addShores()
    {
        std::vector<float> heights = m_stream.heights;
        for (std::size_t row = 0; row < m_stream.rows; ++row) {
            for (std::size_t c = 0; c < m_stream.columns; ++c) {
                const std::size_t i = m_stream.index(row, c);
                if (m_stream.wet[i])
                    continue;
                float sum = 0;
                float count = 0;
                forAround(row, c, [&](std::size_t other) {
                    sum += m_stream.heights[other];
                    ++count;
                });
                if (count == 0)
                    continue;
                heights[i] = sum / count;
                if (m_bed[i] < heights[i])
                    heights[i] = std::max(heights[i] - Rim, m_bed[i] - Film);
            }
        }
        m_stream.heights = std::move(heights);
    }

    // Rounds off the edges between its steps. The lip stays, because the pool ends there.
    void even()
    {
        for (int round = 0; round < 2; ++round) {
            std::vector<float> heights = m_stream.heights;
            for (std::size_t row = 1; row < m_stream.rows; ++row) {
                for (std::size_t c = 0; c < m_stream.columns; ++c) {
                    const std::size_t i = m_stream.index(row, c);
                    if (std::isnan(m_stream.heights[i]))
                        continue;
                    float sum = 0;
                    float count = 0;
                    forAround(row, c, [&](std::size_t other) {
                        sum += m_stream.heights[other];
                        ++count;
                    });
                    heights[i] = sum / count;
                    if (m_stream.wet[i])
                        heights[i] = std::max(heights[i], m_bed[i] + Film);
                }
            }
            m_stream.heights = std::move(heights);
        }
    }

    const FallCourse &m_course;
    FallStream m_stream;
    std::vector<float> m_bed; // the ground's height
    std::vector<float> m_drops; // how far the water fell in the last step, for each column
    std::size_t m_firstLip = 0; // columns
    std::size_t m_lastLip = 0;
    float m_lipWidth = 0; // metres
    float m_width = 0; // metres, the least once it has gathered
    float m_depth = 0;
};

} // namespace

std::array<float, 2> FallStream::placeOf(std::size_t row, std::size_t column) const
{
    const float along = begin + float(row) * step;
    const float across = left + float(column) * step;
    return {way[0] * along - way[1] * across, way[1] * along + way[0] * across};
}

std::optional<float> FallStream::heightAt(float along, float across) const
{
    const float row = (along - begin) / step;
    const float column = (across - left) / step;
    if (row < 0 || column < 0 || row > float(rows - 1) || column > float(columns - 1))
        return std::nullopt;
    const auto r = std::min(std::size_t(row), rows - 2);
    const auto c = std::min(std::size_t(column), columns - 2);
    const float down = row - float(r);
    const float aside = column - float(c);
    const float height = std::lerp(
            std::lerp(heights[index(r, c)], heights[index(r, c + 1)], aside),
            std::lerp(heights[index(r + 1, c)], heights[index(r + 1, c + 1)], aside), down);
    if (std::isnan(height))
        return std::nullopt;
    return height;
}

std::optional<std::pair<float, float>> FallStream::sidesOf(std::size_t row) const
{
    std::optional<std::pair<float, float>> sides;
    for (std::size_t column = 0; column < columns; ++column) {
        if (!wet[index(row, column)])
            continue;
        const float across = left + float(column) * step;
        if (!sides)
            sides = {across, across};
        sides->second = across;
    }
    return sides;
}

std::optional<FallStream> findFallStream(const PlayfieldGround &ground, const FallCourse &course)
{
    if (course.end <= course.begin || course.top <= course.foot)
        return std::nullopt;
    return StreamFinder(ground, course).find();
}

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#include "fall_sheet.h"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace neweden {

namespace {

constexpr float OnLine = 1e-3f; // metres from a line within which a corner lies on it
constexpr float NearLevel = 2; // metres from the river's level within which a triangle is its

struct Placed
{
    LiquidCorner corner;
    float along = 0;
    float across = 0;
};

Placed placed(const LiquidCorner &corner, const FallSheetFrame &frame)
{
    const auto &[x, height, z] = corner.place;
    return {corner, frame.way[0] * x + frame.way[1] * z, -frame.way[1] * x + frame.way[0] * z};
}

// The corner between two at a share of the way from a to b. The two are put in the same order
// whichever way round they come, so that the triangles on both sides of an edge get the very same
// corner on it.
Placed between(const Placed &a, const Placed &b, float share)
{
    const bool swapped = std::tie(b.corner.place[0], b.corner.place[2])
            < std::tie(a.corner.place[0], a.corner.place[2]);
    const Placed &from = swapped ? b : a;
    const Placed &to = swapped ? a : b;
    const float t = swapped ? 1 - share : share;
    LiquidCorner corner;
    for (std::size_t i = 0; i < 3; ++i) {
        corner.place[i] = std::lerp(from.corner.place[i], to.corner.place[i], t);
        corner.normal[i] = std::lerp(from.corner.normal[i], to.corner.normal[i], t);
    }
    const float length = std::hypot(corner.normal[0], corner.normal[1], corner.normal[2]);
    if (length > 0) {
        for (float &axis : corner.normal)
            axis /= length;
    }
    for (std::size_t i = 0; i < 2; ++i)
        corner.way[i] = std::lerp(from.corner.way[i], to.corner.way[i], t);
    corner.fall = std::lerp(from.corner.fall, to.corner.fall, t);
    corner.splash = std::lerp(from.corner.splash, to.corner.splash, t);
    corner.isMoved = from.corner.isMoved || to.corner.isMoved;
    return {corner, std::lerp(from.along, to.along, t), std::lerp(from.across, to.across, t)};
}

// A side of a line through the plane: value() is how far in a corner is, kept where it's 0 or more.
struct Side
{
    bool isAlong; // the line is one along (else across) the fall's way
    float at;
    float sign; // 1 keeps what's beyond the line, -1 what's before it

    float value(const Placed &p) const { return ((isAlong ? p.along : p.across) - at) * sign; }
};

std::vector<Placed> clip(const std::vector<Placed> &polygon, const Side &side)
{
    std::vector<Placed> kept;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const Placed &a = polygon[i];
        const Placed &b = polygon[(i + 1) % polygon.size()];
        const float va = side.value(a);
        const float vb = side.value(b);
        if (va >= 0)
            kept.push_back(a);
        if ((va >= 0) != (vb >= 0))
            kept.push_back(between(a, b, va / (va - vb)));
    }
    return kept;
}

// Adds corners at the given places along each edge that lies on the line.
std::vector<Placed> addOnLine(const std::vector<Placed> &polygon, const Side &line,
                              std::span<const float> places)
{
    std::vector<Placed> added;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const Placed &a = polygon[i];
        const Placed &b = polygon[(i + 1) % polygon.size()];
        added.push_back(a);
        if (std::abs(line.value(a)) > OnLine || std::abs(line.value(b)) > OnLine)
            continue;
        // Along the line, the other coordinate runs from a to b.
        const float from = line.isAlong ? a.across : a.along;
        const float to = line.isAlong ? b.across : b.along;
        if (std::abs(to - from) < OnLine)
            continue;
        std::vector<float> inside;
        for (const float place : places) {
            if ((place - from) * (to - place) > OnLine * std::abs(to - from))
                inside.push_back(place);
        }
        std::ranges::sort(inside, [from, to](float x, float y) {
            return (x - from) * (to - from) < (y - from) * (to - from);
        });
        for (const float place : inside)
            added.push_back(between(a, b, (place - from) / (to - from)));
    }
    return added;
}

// Splits a convex polygon into triangles, around a corner that isn't on the line, so that no
// triangle is a sliver along it.
void addTriangles(std::vector<LiquidCorner> &corners, const std::vector<Placed> &polygon,
                  const Side &line)
{
    if (polygon.size() < 3)
        return;
    std::size_t apex = 0;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        if (std::abs(line.value(polygon[i])) > OnLine) {
            apex = i;
            break;
        }
    }
    for (std::size_t k = 1; k + 1 < polygon.size(); ++k) {
        const Placed &b = polygon[(apex + k) % polygon.size()];
        const Placed &c = polygon[(apex + k + 1) % polygon.size()];
        corners.push_back(polygon[apex].corner);
        corners.push_back(b.corner);
        corners.push_back(c.corner);
    }
}

} // namespace

std::vector<LiquidCorner> cutAroundSheet(std::span<const LiquidCorner> corners,
                                         const FallSheetFrame &frame)
{
    if (frame.columns.size() < 2 || frame.rows.empty())
        return {corners.begin(), corners.end()};
    const float cut = frame.rows.front();
    const float left = frame.columns.front();
    const float right = frame.columns.back();
    // What isn't the sheet's: before the cut; and beyond it, either side of the sheet.
    const Side beforeCut{true, cut, -1};
    const Side beyondCut{true, cut, 1};
    const Side leftOf{false, left, -1};
    const Side rightOf{false, right, 1};
    std::vector<LiquidCorner> kept;
    for (std::size_t i = 0; i + 2 < corners.size(); i += 3) {
        const auto nearLevel = [&frame](const LiquidCorner &corner) {
            return std::abs(corner.place[1] - frame.level) < NearLevel;
        };
        if (!nearLevel(corners[i]) && !nearLevel(corners[i + 1]) && !nearLevel(corners[i + 2])) {
            kept.insert(kept.end(), corners.begin() + std::ptrdiff_t(i),
                        corners.begin() + std::ptrdiff_t(i + 3));
            continue;
        }
        const std::vector<Placed> triangle{placed(corners[i], frame), placed(corners[i + 1], frame),
                                           placed(corners[i + 2], frame)};
        // Before the cut: its edge on the cut gets the sheet's columns.
        const Side cutLine{true, cut, 1};
        const std::vector<Placed> before = clip(triangle, beforeCut);
        std::vector<float> columns;
        for (const float column : frame.columns)
            columns.push_back(column);
        addTriangles(kept, addOnLine(before, cutLine, columns), cutLine);
        // Beside the sheet: its edge along the sheet's side gets the sheet's rows.
        const std::vector<Placed> beyond = clip(triangle, beyondCut);
        const Side leftLine{false, left, 1};
        const Side rightLine{false, right, 1};
        addTriangles(kept, addOnLine(clip(beyond, leftOf), leftLine, frame.rows), leftLine);
        addTriangles(kept, addOnLine(clip(beyond, rightOf), rightLine, frame.rows), rightLine);
    }
    return kept;
}

} // namespace neweden

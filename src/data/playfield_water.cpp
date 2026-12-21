// SPDX-License-Identifier: GPL-3.0-only
// The format was worked out by the Modern Anarchy Online project (see THIRD-PARTY-NOTICES.md).
#include "playfield_water.h"

#include "little_endian.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <utility>

namespace neweden {

namespace {

using Bytes = std::span<const std::byte>;
using Point = std::array<float, 3>;

constexpr std::size_t RecordHeaderSize = 12; // type, id, version
constexpr std::size_t NameSize = 32;
constexpr std::size_t ExtraHeaderSize = 44; // only in format versions above 8
constexpr std::uint32_t OldestVersion = 7;
constexpr std::size_t AttractorSize = 44; // two positions, a rotation and a number
constexpr std::size_t PointSize = 12;
constexpr std::size_t TriangleSize = 6;
constexpr std::uint32_t TypeMask = 0x1f;

// Reads one value after another. Once something is missing, every later read fails too.
class Reader
{
public:
    explicit Reader(Bytes data) : m_data(data) {}

    bool failed() const { return m_failed; }

    // Counts come from the file, so their sizes can't be multiplied before they are checked.
    Bytes take(std::size_t size, std::size_t count = 1)
    {
        if (m_failed || count > m_data.size() / size) {
            m_failed = true;
            return {};
        }
        const Bytes taken = m_data.first(size * count);
        m_data = m_data.subspan(size * count);
        return taken;
    }

    std::uint32_t number()
    {
        const Bytes bytes = take(4);
        return bytes.empty() ? 0 : little32(bytes, 0);
    }

private:
    Bytes m_data;
    bool m_failed = false;
};

} // namespace

std::optional<std::vector<WaterTriangle>> readPlayfieldWater(std::span<const std::byte> record,
                                                             std::string &error)
{
    const auto damaged = [&](const char *reason) {
        error = std::string("the playfield record is damaged: ") + reason;
        return std::nullopt;
    };

    Reader reader(record);
    reader.take(RecordHeaderSize);
    const std::uint32_t version = reader.number();
    const std::uint32_t playfield = reader.number();
    reader.take(NameSize);
    const std::uint32_t ground = reader.number();
    reader.number();
    const std::uint32_t zones = reader.number();
    if (version > 8)
        reader.take(ExtraHeaderSize);
    if (reader.failed())
        return damaged("it is cut off");
    if (version < OldestVersion) {
        error = "the playfield is stored in an unknown format";
        return std::nullopt;
    }
    if (ground != playfield) {
        error = "the playfield isn't outdoors";
        return std::nullopt;
    }

    for (std::uint32_t i = 0; i < zones && !reader.failed(); ++i) {
        const std::uint32_t attractors = reader.number();
        reader.take(AttractorSize, attractors);
    }

    std::vector<WaterTriangle> water;
    const std::uint32_t surfaces = reader.number();
    for (std::uint32_t i = 0; i < surfaces && !reader.failed(); ++i) {
        const std::uint32_t type = reader.number() & TypeMask;
        const std::uint32_t pointCount = reader.number();
        const Bytes pointData = reader.take(PointSize, pointCount);
        const std::uint32_t triangleCount = reader.number();
        const Bytes triangleData = reader.take(TriangleSize, triangleCount);
        if (reader.failed())
            break;

        std::vector<Point> points(pointCount);
        Point middle{};
        for (std::size_t p = 0; p < points.size(); ++p) {
            for (std::size_t axis = 0; axis < 3; ++axis) {
                const float value =
                        std::bit_cast<float>(little32(pointData, p * PointSize + axis * 4));
                if (!std::isfinite(value))
                    return damaged("its water has an impossible position");
                points[p][axis] = value;
                middle[axis] += value / float(pointCount);
            }
        }

        // The original game ignores the triangles of still water, and fans it out from its middle.
        const bool falls = type & 1;
        if (!falls && points.size() != 3) {
            for (std::size_t p = 0; p < points.size(); ++p)
                water.push_back({type, {middle, points[p], points[(p + 1) % points.size()]}});
            continue;
        }
        for (std::size_t t = 0; t < triangleCount; ++t) {
            WaterTriangle triangle{type, {}};
            for (std::size_t corner = 0; corner < 3; ++corner) {
                const std::size_t point = little16(triangleData, t * TriangleSize + corner * 2);
                if (point >= points.size())
                    return damaged("its water has a corner that doesn't exist");
                triangle.corners[corner] = points[point];
            }
            water.push_back(triangle);
        }
    }
    if (reader.failed())
        return damaged("it is cut off");
    return water;
}

std::optional<float> stillLevelAt(std::span<const WaterTriangle> water, float x, float z)
{
    std::optional<float> highest;
    for (const WaterTriangle &triangle : water) {
        if (triangle.type & 1)
            continue;
        const auto &[a, b, c] = triangle.corners;
        const double area = (double(b[0]) - a[0]) * (double(c[2]) - a[2])
                - (double(c[0]) - a[0]) * (double(b[2]) - a[2]);
        if (area == 0)
            continue;
        const double east = double(x) - a[0];
        const double north = double(z) - a[2];
        const double toB = (east * (double(c[2]) - a[2]) - north * (double(c[0]) - a[0])) / area;
        const double toC = (north * (double(b[0]) - a[0]) - east * (double(b[2]) - a[2])) / area;
        constexpr double Edge = 1e-4; // no place may fall between two triangles
        if (toB < -Edge || toC < -Edge || toB + toC > 1 + Edge)
            continue;
        const auto level = float(a[1] + toB * (double(b[1]) - a[1]) + toC * (double(c[1]) - a[1]));
        if (!highest || level > *highest)
            highest = level;
    }
    return highest;
}

std::array<float, 3> upwardNormal(const WaterTriangle &triangle)
{
    const auto &[a, b, c] = triangle.corners;
    const Point toB{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const Point toC{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    const Point normal{toB[1] * toC[2] - toB[2] * toC[1], toB[2] * toC[0] - toB[0] * toC[2],
                       toB[0] * toC[1] - toB[1] * toC[0]};
    if (normal[1] < 0)
        return {-normal[0], -normal[1], -normal[2]};
    return normal;
}

std::vector<std::size_t> findFalls(std::span<const WaterTriangle> water, float alike)
{
    // Follows each triangle to the one that stands for its fall.
    std::vector<std::size_t> fallOf(water.size());
    std::iota(fallOf.begin(), fallOf.end(), std::size_t(0));
    const auto find = [&fallOf](std::size_t i) {
        while (fallOf[i] != i)
            i = fallOf[i] = fallOf[fallOf[i]];
        return i;
    };
    const auto runAlike = [&](std::size_t i, std::size_t other) {
        const Point a = upwardNormal(water[i]);
        const Point b = upwardNormal(water[other]);
        const float lengths = std::hypot(a[0], a[2]) * std::hypot(b[0], b[2]);
        return a[0] * b[0] + a[2] * b[2] >= alike * lengths;
    };
    std::map<std::pair<std::uint32_t, Point>, std::vector<std::size_t>> corners;
    for (std::size_t i = 0; i < water.size(); ++i) {
        if (!(water[i].type & 1))
            continue;
        for (const Point &corner : water[i].corners) {
            std::vector<std::size_t> &others = corners[{water[i].type, corner}];
            for (const std::size_t other : others) {
                if (alike <= -1 || runAlike(i, other))
                    fallOf[find(i)] = find(other);
            }
            others.push_back(i);
        }
    }
    for (std::size_t i = 0; i < water.size(); ++i)
        fallOf[i] = find(i);
    return fallOf;
}

std::vector<std::array<float, 2>> flowDirections(std::span<const WaterTriangle> water,
                                                 std::span<const std::size_t> falls)
{
    // A slope's upward normal leans the way that it falls. Its length counts by the area.
    std::vector<std::array<float, 2>> sums(water.size());
    for (std::size_t i = 0; i < water.size(); ++i) {
        if (!(water[i].type & 1))
            continue;
        const Point normal = upwardNormal(water[i]);
        std::array<float, 2> &sum = sums[falls[i]];
        sum[0] += normal[0];
        sum[1] += normal[2];
    }
    std::vector<std::array<float, 2>> result(water.size());
    for (std::size_t i = 0; i < water.size(); ++i) {
        const std::array<float, 2> sum = sums[falls[i]];
        const float length = std::hypot(sum[0], sum[1]);
        if ((water[i].type & 1) && length > 0)
            result[i] = {sum[0] / length, sum[1] / length};
    }
    return result;
}

float distanceTo(const WaterTriangle &triangle, float x, float z)
{
    int left = 0;
    int right = 0;
    float nearest = std::numeric_limits<float>::infinity();
    for (std::size_t i = 0; i < 3; ++i) {
        const Point &from = triangle.corners[i];
        const Point &to = triangle.corners[(i + 1) % 3];
        const float alongX = to[0] - from[0];
        const float alongZ = to[2] - from[2];
        const float east = x - from[0];
        const float north = z - from[2];
        const float side = alongX * north - alongZ * east;
        left += side >= 0;
        right += side <= 0;
        const float length = alongX * alongX + alongZ * alongZ;
        const float part = length > 0
                ? std::clamp((east * alongX + north * alongZ) / length, 0.0f, 1.0f) : 0.0f;
        nearest = std::min(nearest, std::hypot(east - part * alongX, north - part * alongZ));
    }
    const bool flat = left == 3 && right == 3; // all corners on one line
    return !flat && (left == 3 || right == 3) ? 0 : nearest;
}

} // namespace neweden

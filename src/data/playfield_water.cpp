// SPDX-License-Identifier: GPL-3.0-only
// The format was worked out by the Modern Anarchy Online project (see THIRD-PARTY-NOTICES.md).
#include "playfield_water.h"

#include "little_endian.h"

#include <bit>
#include <cmath>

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

} // namespace neweden

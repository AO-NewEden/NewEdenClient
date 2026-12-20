// SPDX-License-Identifier: GPL-3.0-only
// The format was worked out by Modern Anarchy Online (see THIRD-PARTY-NOTICES.md).
//
// The file starts with a version and the position of every zone, a square of the playfield. Then come
// the objects that belong to the whole playfield, two lists of simple lights, and the zones. A zone
// has the numbers of the playfield's objects that reach into it, four lists of objects, and lights.
#include "placed_objects.h"

#include "little_endian.h"

#include <bit>
#include <cmath>
#include <numbers>
#include <utility>

namespace neweden {

namespace {

constexpr std::uint32_t KnownVersion = 1;
constexpr std::uint32_t NoCommonPart = 4; // in place of the common part's size
constexpr std::size_t SimpleLightSize = 18;

constexpr std::uint32_t ShearedFlag = 1;
constexpr std::uint32_t ColorFlag = 4;
constexpr int TurnShift = 7; // of the turn, above the flags

using Quaternion = std::array<float, 4>;

// Reads until something is missing. After that, it returns zeros and stays failed.
class Reader
{
public:
    explicit Reader(std::span<const std::byte> data) : m_data(data) { }

    std::uint32_t number(std::size_t size) // up to 4 bytes
    {
        const auto bytes = take(size);
        std::uint32_t value = 0;
        for (std::size_t i = 0; i < bytes.size(); ++i)
            value |= std::to_integer<std::uint32_t>(bytes[i]) << (8 * i);
        return value;
    }

    std::array<float, 3> position()
    {
        std::array<float, 3> values{};
        for (float &value : values) {
            value = std::bit_cast<float>(number(4));
            if (!std::isfinite(value))
                m_failed = true;
        }
        return values;
    }

    std::span<const std::byte> take(std::size_t size)
    {
        if (m_failed || size > m_data.size()) {
            m_failed = true;
            return {};
        }
        const auto result = m_data.first(size);
        m_data = m_data.subspan(size);
        return result;
    }

    bool failed() const { return m_failed; }
    bool isAtEnd() const { return !m_failed && m_data.empty(); }

private:
    std::span<const std::byte> m_data;
    bool m_failed = false;
};

Quaternion turnAround(int axis, float degrees)
{
    const float half = degrees * std::numbers::pi_v<float> / 360;
    Quaternion result{0, 0, 0, std::cos(half)};
    result[std::size_t(axis)] = std::sin(half);
    return result;
}

// The second turn comes after the first.
Quaternion combine(const Quaternion &first, const Quaternion &second)
{
    const auto &[x1, y1, z1, w1] = first;
    const auto &[x2, y2, z2, w2] = second;
    return {w2 * x1 + x2 * w1 + y2 * z1 - z2 * y1, w2 * y1 - x2 * z1 + y2 * w1 + z2 * x1,
            w2 * z1 + x2 * y1 - y2 * x1 + z2 * w1, w2 * w1 - x2 * x1 - y2 * y1 - z2 * z1};
}

// Around y, then x, then z. All three are packed into one number, in whole degrees.
Quaternion unpackTurn(std::uint32_t packed)
{
    constexpr std::uint32_t StraightUp = 180 * 360 * 360; // from here on, x is at its limit
    std::uint32_t x = 180;
    if (packed >= StraightUp) {
        packed -= StraightUp;
    } else {
        x = packed % 180;
        packed /= 180;
    }
    const Quaternion aroundY = turnAround(1, float(packed % 360));
    const Quaternion aroundX = turnAround(0, float(x) - 90);
    const Quaternion aroundZ = turnAround(2, float(packed / 360));
    return combine(combine(aroundY, aroundX), aroundZ);
}

// Sheared objects only turn around y, which leaves room for the stretch and the shear.
void unpackSheared(std::uint32_t packed, PlacedObject &object)
{
    constexpr std::uint32_t FullTurn = 630;
    constexpr std::uint32_t Stretches = 211;
    object.rotation = turnAround(1, float(packed % FullTurn) * 360 / FullTurn);
    object.stretch = float(packed / FullTurn % Stretches) / 100 + 0.5f;
    object.shear = float(packed / FullTurn / Stretches) / 100 - 1.25f;
}

PlacedObject readObject(Reader &reader)
{
    PlacedObject object;
    object.position = reader.position();
    const std::uint32_t flags = reader.number(4);
    object.model = reader.number(4);
    object.scale = float(reader.number(1)) / 100 + 0.1f;

    std::uint32_t swaps = reader.number(1);
    for (std::uint32_t first = 0; swaps > 0 && !reader.failed(); first += 32) {
        const std::uint32_t parts = reader.number(4); // one bit for each part that is swapped
        for (std::uint32_t i = 0; i < 32 && swaps > 0; ++i) {
            if (parts >> i & 1) {
                object.textures.push_back({first + i, reader.number(4)});
                --swaps;
            }
        }
    }

    if (flags & ColorFlag)
        object.color = reader.number(4);
    if (flags & ShearedFlag)
        unpackSheared(flags >> TurnShift, object);
    else
        object.rotation = unpackTurn(flags >> TurnShift);
    return object;
}

void readObjects(Reader &reader, std::vector<PlacedObject> &objects)
{
    const std::uint32_t count = reader.number(2);
    for (std::uint32_t i = 0; i < count && !reader.failed(); ++i) {
        PlacedObject object = readObject(reader);
        if (object.model != 0)
            objects.push_back(std::move(object));
    }
}

void readLights(Reader &reader, std::vector<PlacedLight> &lights)
{
    const std::uint32_t count = reader.number(2);
    for (std::uint32_t i = 0; i < count && !reader.failed(); ++i) {
        PlacedLight light;
        light.position = reader.position();
        light.rotation = unpackTurn(reader.number(4) >> TurnShift);
        const std::uint32_t flags = reader.number(1);
        for (std::uint8_t &value : light.color)
            value = std::uint8_t(reader.number(1));

        light.kind = std::uint8_t(flags & 0x1f);
        const bool isSpot = light.kind == std::uint8_t(PlacedLight::Kind::Spot);
        if (isSpot || light.kind == std::uint8_t(PlacedLight::Kind::Point)) {
            light.range = float(reader.number(2));
            light.falloff[0] = float(reader.number(2)) / 100;
            light.falloff[1] = float(reader.number(2)) / 10000;
            light.falloff[2] = float(reader.number(2)) / (flags & 0x40 ? 10000.0f : 1000000.0f);
        }
        if (isSpot) {
            light.innerAngle = float(reader.number(2));
            light.outerAngle = float(reader.number(2));
        }
        if (!(flags & 0x80)) // the original leaves these out
            lights.push_back(light);
    }
}

// Where each zone starts. The list ends at the first zone, or at a number that is too small to be a
// position.
std::vector<std::size_t> readZoneStarts(std::span<const std::byte> file, std::size_t &position)
{
    std::vector<std::size_t> starts;
    while (position + 4 <= file.size() && (starts.empty() || position < starts.front())) {
        const std::size_t start = little32(file, position);
        if (start < position + 4 || (!starts.empty() && start < starts.back()))
            break;
        starts.push_back(start);
        position += 4;
    }
    return starts;
}

// The objects of the whole playfield. Returns false if it's damaged.
bool readCommonPart(std::span<const std::byte> part, PlacedObjects &result)
{
    Reader reader(part);
    if (reader.number(4) != NoCommonPart) {
        readObjects(reader, result.objects);
        // Nothing needs these yet. It isn't clear how the two lists differ.
        for (int list = 0; list < 2; ++list) {
            const std::uint32_t count = reader.number(2);
            reader.take(count * SimpleLightSize);
        }
    }
    return reader.isAtEnd();
}

bool readZone(std::span<const std::byte> zone, PlacedObjects &result)
{
    Reader reader(zone);
    const std::uint32_t common = reader.number(2);
    reader.take(std::size_t(common) * 2); // they are read already
    for (int list = 0; list < 4; ++list)
        readObjects(reader, result.objects);
    readLights(reader, result.lights);
    return reader.isAtEnd();
}

} // namespace

std::optional<PlacedObjects> readPlacedObjects(std::span<const std::byte> file, std::string &error)
{
    if (file.size() < 4 || little32(file, 0) != KnownVersion) {
        error = "the object placements are in an unknown format";
        return std::nullopt;
    }

    std::size_t position = 4;
    const std::vector<std::size_t> starts = readZoneStarts(file, position);
    if (starts.empty() || starts.back() > file.size()) {
        error = "the list of zones is damaged";
        return std::nullopt;
    }

    PlacedObjects result;
    if (position < starts.front()
        && !readCommonPart(file.subspan(position, starts.front() - position), result)) {
        error = "the playfield's common objects are damaged";
        return std::nullopt;
    }
    for (std::size_t i = 0; i < starts.size(); ++i) {
        const std::size_t end = i + 1 < starts.size() ? starts[i + 1] : file.size();
        if (!readZone(file.subspan(starts[i], end - starts[i]), result)) {
            error = "the objects of zone " + std::to_string(i) + " are damaged";
            return std::nullopt;
        }
    }
    return result;
}

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#include "cirrus_map.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <random>

namespace neweden {

namespace {

constexpr std::size_t Large = 5; // clouds, with much room between them
constexpr std::size_t Small = 12;
constexpr float Unit = 65536; // of ice, in the whole numbers it's counted in

// All lengths are in sides of the map.
struct Place
{
    float x = 0;
    float y = 0;
};

float valueAt(std::int32_t x, std::int32_t y)
{
    std::uint32_t mixed = std::uint32_t(x) * 0x8da6b343u ^ std::uint32_t(y) * 0xd8163841u;
    mixed = (mixed ^ (mixed >> 13)) * 0x5bd1e995u;
    mixed ^= mixed >> 15;
    return float(mixed & 0xffff) / 32768 - 1;
}

// Smooth, from -1 to 1. It bends hairs near each other in the same way, so that they form locks.
float stir(float x, float y)
{
    const float left = std::floor(x);
    const float top = std::floor(y);
    const auto ease = [](float part) { return part * part * (3 - 2 * part); };
    const float across = ease(x - left);
    const float down = ease(y - top);
    const auto column = std::int32_t(left);
    const auto row = std::int32_t(top);
    return std::lerp(std::lerp(valueAt(column, row), valueAt(column + 1, row), across),
                     std::lerp(valueAt(column, row + 1), valueAt(column + 1, row + 1), across),
                     down);
}

// Averages each pixel with its neighbours in the same row, over the edges too, and swaps rows and
// columns. Done twice, it has blurred both ways and the picture is upright again.
void blurRows(const std::vector<float> &from, std::vector<float> &to, std::uint32_t size,
              std::uint32_t radius)
{
    const std::uint32_t width = 2 * radius + 1;
    for (std::uint32_t row = 0; row < size; ++row) {
        const float *line = from.data() + std::size_t(row) * size;
        double sum = 0;
        for (std::uint32_t i = 0; i < width; ++i)
            sum += line[(i + size - radius) % size];
        for (std::uint32_t column = 0; column < size; ++column) {
            to[std::size_t(column) * size + row] = float(sum / width);
            sum += line[(column + radius + 1) % size] - line[(column + size - radius) % size];
        }
    }
}

class CloudPainter
{
public:
    CloudPainter(std::uint32_t size, std::vector<std::uint32_t> &ice, std::size_t cloud)
        : m_size(size), m_ice(ice), m_random(std::uint32_t(cloud) * 7919 + 11)
    {
        for (int i = 0; i < 5; ++i)
            m_random(); // the first ones after similar seeds are similar
    }

    void paintBand(Place start, float length, int hairs)
    {
        // It bends up more and more, into a hook at its end.
        const float heading = 0.12f + 0.14f * spread();
        const float bow = 0.15f + 0.2f * next();
        const float hook = 1.2f * next();
        const float width = length * (0.09f + 0.08f * next());
        const float own = 40 * next(); // so that no two are patchy in the same way

        constexpr int Points = 300;
        std::vector<Place> spine{start};
        std::vector<float> headings{heading};
        for (int i = 1; i <= Points; ++i) {
            const float along = float(i) / Points;
            const float angle = heading - bow * along - hook * std::pow(along, 5.0f)
                    + 0.1f * stir(along * 5 + own, own);
            headings.push_back(angle);
            spine.push_back({spine.back().x + std::cos(angle) * length / Points,
                             spine.back().y + std::sin(angle) * length / Points});
        }

        for (int i = 0; i < hairs; ++i) {
            const float along = next() * 0.93f;
            const auto point = std::size_t(along * Points);
            const float tilt = headings[point];
            // Widest before its middle, and narrow in the hook.
            const float wide = width * std::pow(std::sin(3.14159f * std::pow(along * 0.97f + 0.015f, 0.8f)), 0.7f)
                    * (0.85f + 0.75f * stir(along * 9 + own, 3));
            // Dense along its lower edge, and thinner the farther up.
            const float up = std::pow(next(), 1.3f);
            const float beside = -wide * up + 0.13f * wide * spread();
            const Place from{spine[point].x - std::sin(tilt) * beside,
                             spine[point].y + std::cos(tilt) * beside};
            const float patches = stir(along * 11 + own, up * 3 + own)
                    + 0.6f * stir(along * 27 + own, up * 8 + own);
            const float patchy = std::clamp(0.55f + 0.9f * patches, 0.03f, 1.6f);
            const float frays = up * std::sqrt(up);
            paintHair(from, tilt - 0.12f * frays, length * (0.06f + 0.18f * next()),
                      -1.1f * frays * next(), 0.2f + 0.7f * frays, 0.07f * patchy * (1 - 0.6f * up));
        }
    }

    void paintFeather(Place start, float length, int hairs)
    {
        // The wind combs them all about the same way. Most have their barbs on the same side.
        const float heading = 0.36f + 0.2f * spread();
        const float bow = 0.4f * spread();
        const float side = next() < 0.85f ? -1.0f : 1.0f;

        constexpr int Points = 200;
        std::vector<Place> spine{start};
        std::vector<float> headings{heading};
        for (int i = 1; i <= Points; ++i) {
            const float along = float(i) / Points;
            const float angle = heading + bow * along
                    + 0.16f * stir(along * 4 + start.x * 50, start.y * 50);
            headings.push_back(angle);
            spine.push_back({spine.back().x + std::cos(angle) * length / Points,
                             spine.back().y + std::sin(angle) * length / Points});
        }

        struct Lock
        {
            float along, length, turning, ice;
        };
        std::vector<Lock> locks;
        const int lockCount = 14 + int(length * 70);
        for (int i = 0; i < lockCount; ++i) {
            const float along = (float(i) + next()) / float(lockCount);
            // The longest are in the middle.
            const float full = std::sqrt(std::sin(3.14159f * std::clamp(along * 0.85f + 0.1f, 0.0f, 1.0f)));
            const float drawn = next();
            locks.push_back({along * 0.9f, length * full * (0.2f + 0.34f * drawn * drawn + 0.1f * next()),
                             0.55f + 0.9f * next(), 0.25f + next()});
        }

        for (int i = 0; i < hairs; ++i) {
            const bool isBarb = i % 4 != 0;
            const Lock &lock = locks[std::min(std::size_t(next() * float(locks.size())),
                                              locks.size() - 1)];
            const float along = std::clamp(isBarb ? lock.along + 0.03f * spread() : next() * 0.8f,
                                           0.0f, 1.0f);
            const auto point = std::size_t(along * Points);
            const float tilt = headings[point];
            // The spine is thickest in its middle.
            const float thick = 0.35f + 0.65f * std::sin(3.14159f * along);
            const float beside = length * thick * (isBarb ? 0.018f : 0.04f) * spread();
            const Place from{spine[point].x - std::sin(tilt) * beside,
                             spine[point].y + std::cos(tilt) * beside};
            if (isBarb) {
                paintHair(from, tilt + side * 0.1f, lock.length * (0.5f + 0.7f * next()),
                          side * lock.turning * (0.75f + 0.5f * next()), 0.8f, 0.17f * lock.ice);
            } else {
                // Long strands, some of which leave the spine on its smooth side.
                const float leaving = next();
                paintHair(from, tilt - side * 0.06f * leaving, length * (0.15f + 0.5f * next()),
                          -side * 0.3f * leaving, 0.2f, 0.075f * thick);
            }
        }
    }

    // From 0 to 1. The standard library's own distributions differ between systems.
    float next() { return float(m_random() - m_random.min()) / float(m_random.max()); }

private:
    // Around 0, mostly within 1 of it.
    float spread() { return (next() + next() + next() + next() - 2) * 0.9f; }

    void addIce(Place place, float ice)
    {
        const float x = (place.x - std::floor(place.x)) * float(m_size);
        const float y = (place.y - std::floor(place.y)) * float(m_size);
        const auto column = std::uint32_t(x);
        const auto row = std::uint32_t(y);
        const float right = x - float(column);
        const float below = y - float(row);
        const auto add = [this, ice](std::uint32_t c, std::uint32_t r, float share) {
            std::atomic_ref(m_ice[std::size_t(r % m_size) * m_size + c % m_size])
                    .fetch_add(std::uint32_t(ice * share * Unit), std::memory_order_relaxed);
        };
        add(column, row, (1 - right) * (1 - below));
        add(column + 1, row, right * (1 - below));
        add(column, row + 1, (1 - right) * below);
        add(column + 1, row + 1, right * below);
    }

    // Heading and turning are in radians, clockwise on the map, and turning is over the whole hair.
    void paintHair(Place place, float heading, float length, float turning, float ruffled, float ice)
    {
        const int steps = std::max(int(length * float(m_size)), 2);
        const float step = length / float(steps);
        for (int i = 0; i < steps; ++i) {
            // It follows the spine at first, and bends and frays towards its tip.
            const float along = float(i) / float(steps);
            const float stirred = stir(place.x * 30, place.y * 30)
                    + 0.7f * stir(place.x * 90, place.y * 90);
            const float angle = heading + turning * along * std::sqrt(along)
                    + ruffled * stirred * (0.15f + along);
            place.x += std::cos(angle) * step;
            place.y += std::sin(angle) * step;
            addIce(place, ice * std::min(along * 5, 1.0f) * (1 - along));
        }
    }

    const std::uint32_t m_size;
    std::vector<std::uint32_t> &m_ice;
    std::minstd_rand m_random;
};

} // namespace

CirrusPainter::CirrusPainter(CirrusKind kind, std::uint32_t size)
    : m_kind(kind), m_size(size), m_ice(std::size_t(size) * size)
{
}

std::size_t CirrusPainter::count() const
{
    return Large + Small;
}

void CirrusPainter::paint(std::size_t cloud)
{
    CloudPainter painter(m_size, m_ice, cloud);
    const bool isLarge = cloud < Large;
    Place start{painter.next(), painter.next()};
    if (isLarge)
        start = {(float(cloud) + 0.6f * start.x) / Large,
                 std::fmod(float(cloud) * 0.41f + 0.12f * start.y, 1.0f)};
    const float drawn = painter.next();
    if (m_kind == CirrusKind::Bands)
        painter.paintBand(start, isLarge ? 0.45f + 0.35f * drawn : 0.16f + 0.24f * drawn,
                          isLarge ? 36000 : 11000);
    else
        painter.paintFeather(start, isLarge ? 0.42f + 0.22f * drawn : 0.1f + 0.18f * drawn,
                             isLarge ? 17000 : 5500);
}

std::vector<std::byte> CirrusPainter::map() const
{
    // The hairs give the clouds their combed shapes, but no single one may show.
    const float reach = m_kind == CirrusKind::Bands ? 0.0024f : 0.0017f;
    const std::uint32_t radius = std::max(std::uint32_t(std::lround(reach * float(m_size))), 1u);
    std::vector<float> ice(m_ice.size());
    std::ranges::transform(m_ice, ice.begin(), [](std::uint32_t value) {
        return float(value) / Unit;
    });
    std::vector<float> blurred(ice.size());
    for (int i = 0; i < 3; ++i) { // three of these are almost as smooth as a real lens
        blurRows(ice, blurred, m_size, radius);
        blurRows(blurred, ice, m_size, radius);
    }

    std::vector<std::byte> result(ice.size());
    // Ice in front of ice hides less and less.
    std::ranges::transform(ice, result.begin(), [](float value) {
        return std::byte(std::lround(255 * (1 - std::exp(-std::max(value, 0.0f)))));
    });
    return result;
}

} // namespace neweden

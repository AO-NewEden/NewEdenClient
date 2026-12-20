// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>

namespace neweden {

// Reads little-endian data from front to back, until something is missing. After that, it returns
// zeros and stays failed, so it's enough to check once at the end. Loops over a count from the data
// have to check it too.
class ByteReader
{
public:
    explicit ByteReader(std::span<const std::byte> data) : m_data(data) { }

    std::uint32_t number(std::size_t size) // up to 4 bytes
    {
        std::uint32_t value = 0;
        int shift = 0;
        for (const std::byte byte : take(size)) {
            value |= std::to_integer<std::uint32_t>(byte) << shift;
            shift += 8;
        }
        return value;
    }

    float real() { return std::bit_cast<float>(number(4)); }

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

    void fail() { m_failed = true; }
    bool failed() const { return m_failed; }
    bool isAtEnd() const { return !m_failed && m_data.empty(); }
    std::span<const std::byte> rest() const { return m_data; }

private:
    std::span<const std::byte> m_data;
    bool m_failed = false;
};

} // namespace neweden

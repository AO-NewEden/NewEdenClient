// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace neweden {

// The caller checks that the value is inside the data.
inline std::uint16_t little16(std::span<const std::byte> data, std::size_t offset)
{
    return std::uint16_t(std::to_integer<unsigned>(data[offset])
                         | std::to_integer<unsigned>(data[offset + 1]) << 8);
}

inline std::uint32_t little32(std::span<const std::byte> data, std::size_t offset)
{
    return std::uint32_t(little16(data, offset))
            | std::uint32_t(little16(data, offset + 2)) << 16;
}

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <godot_cpp/variant/packed_byte_array.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace neweden {

inline godot::PackedByteArray toPacked(std::span<const std::byte> bytes)
{
    godot::PackedByteArray result;
    result.resize(std::int64_t(bytes.size()));
    if (!bytes.empty())
        std::memcpy(result.ptrw(), bytes.data(), bytes.size());
    return result;
}

// Only as long as the array is there and unchanged.
inline std::span<const std::byte> bytesOf(const godot::PackedByteArray &packed)
{
    return std::as_bytes(std::span(packed.ptr(), std::size_t(packed.size())));
}

} // namespace neweden

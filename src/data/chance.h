// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <algorithm>
#include <cstdint>

namespace neweden {

// A number from 0 to 1, for a stretch of time. It looks random, but is the same on every computer:
// splitmix64, which only uses whole numbers. What is any number that sets one use apart from others.
inline double chance(std::int64_t slot, std::uint64_t what)
{
    std::uint64_t mixed = std::uint64_t(slot) * 0x9e3779b97f4a7c15u + what;
    mixed = (mixed ^ (mixed >> 30)) * 0xbf58476d1ce4e5b9u;
    mixed = (mixed ^ (mixed >> 27)) * 0x94d049bb133111ebu;
    mixed ^= mixed >> 31;
    return double(mixed >> 11) / double(std::uint64_t(1) << 53);
}

// From 0 to 1 without a sudden start or end.
inline double smooth(double part)
{
    part = std::clamp(part, 0.0, 1.0);
    return part * part * (3 - 2 * part);
}

} // namespace neweden

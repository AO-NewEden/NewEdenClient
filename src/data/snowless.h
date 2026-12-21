// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace neweden {

// Reads lines of "no-snow <playfield>", each perhaps with a comment after a #: the playfields where
// no snow lies. Lines starting with # and empty ones are left out. Returns nothing, and says which
// line in error, if one can't be read.
std::optional<std::vector<std::uint32_t>> readSnowless(std::string_view text, std::string &error);

} // namespace neweden

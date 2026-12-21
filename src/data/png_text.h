// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace neweden {

// A line of text inside a PNG file, which picture viewers show with its other details.
struct PngText
{
    std::string name; // 1 to 79 characters
    std::string value;
};

// Returns the file with the texts added. Only for plain ASCII text. Empty if it isn't a PNG file.
std::vector<std::byte> addPngTexts(std::span<const std::byte> file, std::span<const PngText> texts);

} // namespace neweden

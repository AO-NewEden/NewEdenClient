// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "mipmaps.h"

#include <cstddef>
#include <optional>
#include <span>
#include <string>

namespace neweden {

// Unpacks a PNG, JPEG or BMP file. Returns nothing and sets error if it's none of these, or damaged.
//
// The original game hides what many of its images are, by replacing their first four bytes with a
// small number. Those are read too.
std::optional<TextureImage> readImage(std::span<const std::byte> file, std::string &error);

} // namespace neweden

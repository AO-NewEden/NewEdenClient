// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "mipmaps.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace neweden {

// Keeps converted textures as DDS files, so that each is converted only once.
//
// Every file notes which converter and which source it was made from, and a checksum. If any of
// them doesn't match, the texture is converted again and the file replaced. The whole folder can be
// deleted at any time.
//
// Safe to use from several threads, and by several running clients.
class TextureCache
{
public:
    struct Texture
    {
        std::uint32_t type = 0; // of the record it comes from
        std::uint32_t id = 0;
        TextureUse use = TextureUse::Color;
        std::uint8_t cutoff = 0; // see makeMipmaps()
    };

    // Unpacks the source, for example a PNG file. Returns nothing and sets error if it can't.
    using Decode = std::function<std::optional<TextureImage>(std::string &error)>;

    // Installed is a folder that neweden-textures has filled. Textures in it are used first, and
    // nothing in it is ever changed.
    explicit TextureCache(std::filesystem::path folder, std::filesystem::path installed = {});

    // Returns the contents of a DDS file, converting the texture first if needed. Source is what
    // decode will unpack: if it changes, the texture is converted again.
    //
    // Empty with error set if the texture can't be converted. If it only can't be saved, error is
    // set too, but the texture is fine.
    std::vector<std::byte> load(const Texture &texture, std::span<const std::byte> source,
                                const Decode &decode, std::string &error) const;

    std::filesystem::path filePath(const Texture &texture) const;

    // Deletes unfinished files that a crash left behind. Files from the last hour stay, because
    // another client could be writing them.
    void removeLeftovers() const;

private:
    std::filesystem::path m_folder;
    std::filesystem::path m_installed; // empty if there is none
};

} // namespace neweden

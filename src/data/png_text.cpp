// SPDX-License-Identifier: GPL-3.0-only
#include "png_text.h"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>

namespace neweden {

namespace {

constexpr std::array<unsigned char, 8> Signature{0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
constexpr std::size_t HeaderEnd = 33; // the signature and the first chunk, which is always IHDR

void put(std::vector<std::byte> &file, std::uint32_t value)
{
    for (const int shift : {24, 16, 8, 0})
        file.push_back(std::byte(value >> shift & 0xff));
}

void putText(std::vector<std::byte> &file, const PngText &text)
{
    const std::string contents = "tEXt" + text.name + '\0' + text.value;
    put(file, std::uint32_t(contents.size() - 4)); // the type doesn't count
    for (const char character : contents)
        file.push_back(std::byte(character));
    put(file, std::uint32_t(crc32_z(0, reinterpret_cast<const Bytef *>(contents.data()),
                                    contents.size())));
}

} // namespace

std::vector<std::byte> addPngTexts(std::span<const std::byte> file, std::span<const PngText> texts)
{
    if (file.size() < HeaderEnd || std::memcmp(file.data(), Signature.data(), Signature.size()) != 0)
        return {};
    const auto header = file.first(HeaderEnd);
    const auto rest = file.subspan(HeaderEnd);
    std::vector<std::byte> result(header.begin(), header.end());
    for (const PngText &text : texts)
        putText(result, text);
    result.insert(result.end(), rest.begin(), rest.end());
    return result;
}

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#include "texture_cache.h"

#include "dds_file.h"
#include "little_endian.h"

#include <zlib.h>

#include <array>
#include <atomic>
#include <chrono>
#include <fstream>
#include <random>
#include <system_error>
#include <utility>

namespace neweden {

namespace {

// Raise this when the conversion changes, so that every texture is converted again.
constexpr std::uint32_t ConverterVersion = 3;

// Our notes are in a part of the DDS header that other programs leave alone.
constexpr std::size_t NotesStart = 32;
constexpr std::size_t NotesEnd = 76;
constexpr std::uint32_t Mark = 0x4344454e; // "NEDC"

constexpr const char *TemporaryExtension = ".tmp";

using Notes = std::array<std::uint32_t, 5>;

std::uint32_t checksum(std::span<const std::byte> data, std::uint32_t start = 0)
{
    return std::uint32_t(
            crc32_z(start, reinterpret_cast<const Bytef *>(data.data()), data.size()));
}

Notes makeNotes(std::span<const std::byte> file, std::span<const std::byte> source)
{
    const std::uint32_t contents =
            checksum(file.subspan(NotesEnd), checksum(file.first(NotesStart)));
    return {Mark, ConverterVersion, checksum(source), std::uint32_t(source.size()), contents};
}

void writeNotes(std::span<std::byte> file, const Notes &notes)
{
    std::byte *target = &file[NotesStart];
    for (const std::uint32_t value : notes) {
        for (int shift = 0; shift < 32; shift += 8)
            *target++ = std::byte(value >> shift);
    }
}

bool isCurrent(std::span<const std::byte> file, std::span<const std::byte> source)
{
    if (file.size() <= NotesEnd)
        return false;
    const Notes expected = makeNotes(file, source);
    for (std::size_t i = 0; i < expected.size(); ++i) {
        if (little32(file, NotesStart + i * 4) != expected[i])
            return false;
    }
    return true;
}

// Empty if there is no such file.
std::vector<std::byte> readFile(const std::filesystem::path &path)
{
    // Linux opens folders like files, so check first.
    std::error_code problem;
    if (!std::filesystem::is_regular_file(path, problem))
        return {};
    const std::uintmax_t size = std::filesystem::file_size(path, problem);
    if (problem)
        return {};
    std::vector<std::byte> contents(static_cast<std::size_t>(size));
    std::ifstream stream(path, std::ios::binary);
    if (!stream.read(reinterpret_cast<char *>(contents.data()), std::streamsize(size)))
        return {};
    return contents;
}

// Different for every file, also between two clients that run at the same time.
std::string temporaryEnding()
{
    static const std::uint32_t client = std::random_device()();
    static std::atomic<std::uint32_t> count = 0;
    return "." + std::to_string(client) + "-" + std::to_string(count++) + TemporaryExtension;
}

// Writes under another name first, so that nobody ever finds half a file.
bool writeFile(const std::filesystem::path &path, std::span<const std::byte> contents,
               std::string &error)
{
    std::error_code problem;
    std::filesystem::create_directories(path.parent_path(), problem);
    if (problem) {
        error = "its cache folder can't be made: " + problem.message();
        return false;
    }

    std::filesystem::path temporary = path;
    temporary += temporaryEnding();
    std::ofstream stream(temporary, std::ios::binary);
    stream.write(reinterpret_cast<const char *>(contents.data()),
                 std::streamsize(contents.size()));
    stream.close();
    std::error_code ignored;
    if (!stream) {
        std::filesystem::remove(temporary, ignored);
        error = "it can't be written to the cache";
        return false;
    }

    std::filesystem::rename(temporary, path, problem);
    if (problem) {
        std::filesystem::remove(temporary, ignored);
        error = "it can't be saved in the cache: " + problem.message();
        return false;
    }
    return true;
}

const char *useName(TextureUse use)
{
    switch (use) {
    case TextureUse::PackedValues:
        return "packed";
    case TextureUse::NormalMap:
        return "normal";
    case TextureUse::HeightMap:
        return "height";
    case TextureUse::Color:
        break;
    }
    return "color";
}

// Inside the cache's folder.
std::filesystem::path filePlace(const TextureCache::Texture &texture)
{
    std::string name = std::to_string(texture.id) + "-" + useName(texture.use);
    if (texture.cutoff > 0)
        name += "-cutoff" + std::to_string(texture.cutoff);
    return std::filesystem::path(std::to_string(texture.type)) / (name + ".dds");
}

} // namespace

TextureCache::TextureCache(std::filesystem::path folder, std::filesystem::path installed)
    : m_folder(std::move(folder)), m_installed(std::move(installed))
{
}

std::filesystem::path TextureCache::filePath(const Texture &texture) const
{
    return m_folder / filePlace(texture);
}

void TextureCache::removeLeftovers() const
{
    const auto oldest = std::filesystem::file_time_type::clock::now() - std::chrono::hours(1);
    std::error_code problem;
    std::vector<std::filesystem::path> leftovers;
    for (std::filesystem::recursive_directory_iterator entry(m_folder, problem), end;
         !problem && entry != end; entry.increment(problem)) {
        std::error_code unknown;
        if (entry->path().extension() == TemporaryExtension && entry->is_regular_file(unknown)
            && entry->last_write_time(unknown) < oldest && !unknown)
            leftovers.push_back(entry->path());
    }
    for (const std::filesystem::path &leftover : leftovers)
        std::filesystem::remove(leftover, problem);
}

std::vector<std::byte> TextureCache::load(const Texture &texture,
                                          std::span<const std::byte> source, const Decode &decode,
                                          std::string &error) const
{
    std::vector<std::byte> file;
    if (!m_installed.empty()) {
        file = readFile(m_installed / filePlace(texture));
        if (isCurrent(file, source))
            return file;
    }
    const std::filesystem::path path = filePath(texture);
    file = readFile(path);
    if (isCurrent(file, source))
        return file;

    const std::optional<TextureImage> image = decode(error);
    if (!image)
        return {};
    file = makeDds(makeMipmaps(*image, texture.use, texture.cutoff), texture.use);
    if (file.empty()) {
        error = "its size can't be used";
        return {};
    }
    writeNotes(file, makeNotes(file, source));
    writeFile(path, file, error);
    return file;
}

} // namespace neweden

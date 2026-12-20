// SPDX-License-Identifier: MIT
#include "resource_database.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <string_view>
#include <tuple>

namespace neweden {

namespace {

constexpr std::size_t IndexHeaderSize = 0x50;
constexpr std::size_t PageSizeOffset = 0x0c;
constexpr std::size_t FirstLeafOffset = 0x48;

constexpr std::size_t PageHeaderSize = 32;
constexpr std::size_t PageCountOffset = 8;
constexpr std::size_t PageUsedOffset = 10;
constexpr std::size_t PageLevelOffset = 17;
constexpr std::size_t IndexEntrySize = 16;
constexpr std::byte LeafLevel{1};

constexpr std::uint64_t DataHeaderSize = 0x1000;
constexpr std::string_view DataHeaderMark{"FC!SEGM\0", 8};
constexpr unsigned MaxExtraDataFiles = 999; // the file name has three digits

constexpr std::uint16_t RecordMark = 0xfafa;
constexpr std::size_t RecordPrefixSize = 10; // mark, allocated size, used size
constexpr std::size_t RecordKeySize = 12; // type, id, content size

std::uint16_t little16(std::span<const std::byte> data, std::size_t offset)
{
    return std::uint16_t(std::to_integer<unsigned>(data[offset])
                         | std::to_integer<unsigned>(data[offset + 1]) << 8);
}

std::uint32_t little32(std::span<const std::byte> data, std::size_t offset)
{
    return std::uint32_t(little16(data, offset))
            | std::uint32_t(little16(data, offset + 2)) << 16;
}

std::uint32_t big32(std::span<const std::byte> data, std::size_t offset)
{
    return std::to_integer<std::uint32_t>(data[offset]) << 24
            | std::to_integer<std::uint32_t>(data[offset + 1]) << 16
            | std::to_integer<std::uint32_t>(data[offset + 2]) << 8
            | std::to_integer<std::uint32_t>(data[offset + 3]);
}

bool readAt(std::ifstream &stream, std::uint64_t offset, std::span<std::byte> target)
{
    stream.clear();
    stream.seekg(std::streamoff(offset));
    stream.read(reinterpret_cast<char *>(target.data()), std::streamsize(target.size()));
    return stream.good();
}

// Opens the file and finds its size. Returns false if either fails.
bool openFile(const std::filesystem::path &path, std::ifstream &stream, std::uint64_t &size)
{
    std::error_code failure;
    size = std::filesystem::file_size(path, failure);
    if (failure)
        return false;

    stream.open(path, std::ios::binary);
    return stream.is_open();
}

std::string recordName(std::uint32_t type, std::uint32_t id)
{
    return "record " + std::to_string(type) + ":" + std::to_string(id);
}

auto key(const ResourceDatabase::Entry &entry)
{
    return std::tuple(entry.type, entry.id);
}

} // namespace

std::unique_ptr<ResourceDatabase> ResourceDatabase::open(const std::filesystem::path &folder,
                                                         std::string &error)
{
    std::unique_ptr<ResourceDatabase> database(new ResourceDatabase);
    if (!database->openDataFiles(folder, error)
        || !database->readIndex(folder / "ResourceDatabase.idx", error))
        return nullptr;
    return database;
}

bool ResourceDatabase::openDataFiles(const std::filesystem::path &folder, std::string &error)
{
    for (unsigned number = 0; number <= MaxExtraDataFiles; ++number) {
        std::string name = "ResourceDatabase.dat";
        if (number > 0) {
            std::array<char, 8> suffix{};
            std::snprintf(suffix.data(), suffix.size(), ".%03u", number);
            name += suffix.data();

            std::error_code failure;
            if (!std::filesystem::exists(folder / name, failure))
                break;
        }

        DataFile file;
        std::uint64_t size = 0;
        if (!openFile(folder / name, file.stream, size)) {
            error = "can't open " + name;
            return false;
        }

        if (number > 0) {
            std::array<std::byte, DataHeaderMark.size()> mark{};
            if (size < DataHeaderSize || !readAt(file.stream, 0, mark)
                || std::string_view(reinterpret_cast<const char *>(mark.data()), mark.size())
                        != DataHeaderMark) {
                error = name + " has no valid header";
                return false;
            }
            file.headerSize = DataHeaderSize;
        }

        file.start = m_dataSize;
        file.size = size - file.headerSize;
        m_dataSize += file.size;
        m_files.push_back(std::move(file));
    }
    return true;
}

bool ResourceDatabase::readIndex(const std::filesystem::path &path, std::string &error)
{
    std::ifstream stream;
    std::uint64_t fileSize = 0;
    if (!openFile(path, stream, fileSize)) {
        error = "can't open ResourceDatabase.idx";
        return false;
    }

    std::array<std::byte, IndexHeaderSize> header{};
    if (!readAt(stream, 0, header)) {
        error = "the index is too short";
        return false;
    }

    const std::uint32_t pageSize = little32(header, PageSizeOffset);
    if (pageSize < PageHeaderSize + IndexEntrySize || pageSize > 0x10000) {
        error = "the index has an impossible page size";
        return false;
    }

    std::vector<std::byte> page(pageSize);
    std::uint64_t pagesLeft = fileSize / pageSize;
    std::uint32_t offset = little32(header, FirstLeafOffset);
    std::uint32_t previous = 0;

    while (offset != 0) {
        const auto damaged = [&](const char *reason) {
            error = "index page at " + std::to_string(offset) + ": " + reason;
            return false;
        };

        if (pagesLeft-- == 0)
            return damaged("the pages form a loop");
        if (offset % pageSize != 0 || !readAt(stream, offset, page))
            return damaged("not inside the file");
        if (page[PageLevelOffset] != LeafLevel)
            return damaged("not a record page");
        if (little32(page, 4) != previous)
            return damaged("the link back is wrong");

        const std::size_t count = little16(page, PageCountOffset);
        const std::size_t used = little16(page, PageUsedOffset);
        if (used != count * IndexEntrySize || used > pageSize - PageHeaderSize)
            return damaged("the entry count is wrong");

        for (std::size_t i = 0; i < count; ++i) {
            const auto data = std::span<const std::byte>(page).subspan(
                    PageHeaderSize + i * IndexEntrySize, IndexEntrySize);
            const Entry entry{big32(data, 4), big32(data, 8), little32(data, 0)};
            if (!m_entries.empty() && key(m_entries.back()) >= key(entry))
                return damaged("the entries are out of order");
            m_entries.push_back(entry);
        }

        previous = offset;
        offset = little32(page, 0);
    }
    return true;
}

std::span<const ResourceDatabase::Entry> ResourceDatabase::entries(std::uint32_t type) const
{
    const auto range = std::ranges::equal_range(m_entries, type, {}, &Entry::type);
    return {range.begin(), range.end()};
}

bool ResourceDatabase::readData(std::uint64_t position, std::span<std::byte> target) const
{
    if (position > m_dataSize || target.size() > m_dataSize - position)
        return false;

    // A record can continue in the next file.
    const std::lock_guard lock(m_mutex);
    for (DataFile &file : m_files) {
        if (target.empty())
            break;
        if (position >= file.start + file.size)
            continue;

        const std::uint64_t inside = position - file.start;
        const auto length = std::size_t(std::min<std::uint64_t>(target.size(), file.size - inside));
        if (!readAt(file.stream, file.headerSize + inside, target.first(length)))
            return false;
        position += length;
        target = target.subspan(length);
    }
    return target.empty();
}

std::optional<std::vector<std::byte>> ResourceDatabase::read(std::uint32_t type, std::uint32_t id,
                                                             std::string &error) const
{
    const auto found = std::ranges::lower_bound(m_entries, std::tuple(type, id), {}, key);
    if (found == m_entries.end() || key(*found) != std::tuple(type, id)) {
        error = recordName(type, id) + " doesn't exist";
        return std::nullopt;
    }

    const auto damaged = [&](const char *reason) {
        error = recordName(type, id) + " is damaged: " + reason;
        return std::nullopt;
    };

    std::array<std::byte, RecordPrefixSize + RecordKeySize> header{};
    if (!readData(found->position, header))
        return damaged("it isn't inside the data files");
    if (little16(header, 0) != RecordMark)
        return damaged("its start marker is missing");

    const std::uint32_t allocated = little32(header, 2);
    const std::uint32_t used = little32(header, 6);
    if (used < RecordKeySize || used > allocated)
        return damaged("its sizes are wrong");
    if (little32(header, RecordPrefixSize) != type || little32(header, RecordPrefixSize + 4) != id)
        return damaged("it belongs to another record");

    const std::uint32_t size = little32(header, RecordPrefixSize + 8);
    if (size != used - RecordKeySize)
        return damaged("its sizes don't agree");

    // Checked before the allocation, so that a wrong size can't ask for gigabytes.
    const std::uint64_t contents = std::uint64_t(found->position) + header.size();
    if (size > m_dataSize - contents)
        return damaged("it is longer than the data files");

    std::vector<std::byte> data(size);
    if (!readData(contents, data))
        return damaged("it can't be read");
    return data;
}

} // namespace neweden

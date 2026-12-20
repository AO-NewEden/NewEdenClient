// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace neweden {

// Reads the original game's resource database (cd_image/data/db).
//
// ResourceDatabase.idx is a tree of fixed-size pages. Its lowest level is a linked list that holds
// every record's type, id and position, in order. ResourceDatabase.dat, .dat.001 and so on are one
// long stream of records; every file after the first starts with a header that isn't part of it.
//
// The files are never written to, and nothing in them is trusted.
class ResourceDatabase
{
public:
    struct Entry
    {
        std::uint32_t type = 0;
        std::uint32_t id = 0;
        std::uint32_t position = 0;
    };

    // Returns null and sets error if the files are missing or damaged.
    static std::unique_ptr<ResourceDatabase> open(const std::filesystem::path &folder,
                                                  std::string &error);

    // Sorted by type, then id.
    std::span<const Entry> entries() const { return m_entries; }
    std::span<const Entry> entries(std::uint32_t type) const;

    // Returns the record's contents, or nothing and sets error. Safe to call from any thread.
    std::optional<std::vector<std::byte>> read(std::uint32_t type, std::uint32_t id,
                                               std::string &error) const;

private:
    struct DataFile
    {
        std::ifstream stream;
        std::uint64_t start = 0; // position of its first record byte in the stream of records
        std::uint64_t size = 0; // without the header
        std::uint64_t headerSize = 0;
    };

    ResourceDatabase() = default;

    bool openDataFiles(const std::filesystem::path &folder, std::string &error);
    bool readIndex(const std::filesystem::path &path, std::string &error);
    bool readData(std::uint64_t position, std::span<std::byte> target) const;

    std::vector<Entry> m_entries;
    std::uint64_t m_dataSize = 0;
    mutable std::vector<DataFile> m_files;
    mutable std::mutex m_mutex;
};

} // namespace neweden

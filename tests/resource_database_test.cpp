// SPDX-License-Identifier: GPL-3.0-only
// Uses small databases made here, never files from the game.
#include "resource_database.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using neweden::ResourceDatabase;

namespace {

constexpr std::size_t PageSize = 0x1000;
constexpr std::size_t DataHeaderSize = 0x1000;

void putLittle(std::string &data, std::size_t offset, std::uint32_t value, int bytes = 4)
{
    for (int i = 0; i < bytes; ++i)
        data[offset + i] = char(value >> (8 * i));
}

void putBig(std::string &data, std::size_t offset, std::uint32_t value)
{
    for (int i = 0; i < 4; ++i)
        data[offset + i] = char(value >> (24 - 8 * i));
}

struct Record
{
    std::uint32_t type;
    std::uint32_t id;
    std::string contents;
};

// Builds a database with one record per index page, so that page links are used too.
struct TestDatabase
{
    std::filesystem::path folder;
    std::string index;
    std::string data;
    std::vector<std::size_t> positions;

    TestDatabase(const std::string &name, const std::vector<Record> &records)
        : folder(std::filesystem::path(TEST_FOLDER) / name)
        , index((records.size() + 1) * PageSize, '\0')
        , data(16, '\0')
    {
        putLittle(index, 0x0c, PageSize);
        putLittle(index, 0x48, PageSize);

        for (std::size_t i = 0; i < records.size(); ++i) {
            const Record &record = records[i];
            const std::size_t position = data.size();
            positions.push_back(position);

            data.resize(position + 22);
            putLittle(data, position, 0xfafa, 2);
            putLittle(data, position + 2, std::uint32_t(record.contents.size() + 12));
            putLittle(data, position + 6, std::uint32_t(record.contents.size() + 12));
            putLittle(data, position + 10, record.type);
            putLittle(data, position + 14, record.id);
            putLittle(data, position + 18, std::uint32_t(record.contents.size()));
            data += record.contents;

            const std::size_t page = (i + 1) * PageSize;
            const bool last = i + 1 == records.size();
            putLittle(index, page, last ? 0 : std::uint32_t(page + PageSize));
            putLittle(index, page + 4, i == 0 ? 0 : std::uint32_t(page - PageSize));
            putLittle(index, page + 8, 1, 2);
            putLittle(index, page + 10, 16, 2);
            index[page + 17] = 1;
            putLittle(index, page + 32, std::uint32_t(position));
            putBig(index, page + 36, record.type);
            putBig(index, page + 40, record.id);
        }
    }

    // Splits the data into two files if splitAt isn't zero.
    std::unique_ptr<ResourceDatabase> open(std::string &error, std::size_t splitAt = 0) const
    {
        std::filesystem::remove_all(folder);
        std::filesystem::create_directories(folder);
        write("ResourceDatabase.idx", index);
        write("ResourceDatabase.dat", splitAt ? data.substr(0, splitAt) : data);
        if (splitAt) {
            std::string header(DataHeaderSize, '\xff');
            header.replace(0, 8, std::string("FC!SEGM\0", 8));
            write("ResourceDatabase.dat.001", header + data.substr(splitAt));
        }
        return ResourceDatabase::open(folder, error);
    }

    void write(const std::string &name, const std::string &contents) const
    {
        std::ofstream(folder / name, std::ios::binary) << contents;
    }
};

std::string text(const std::vector<std::byte> &data)
{
    return {reinterpret_cast<const char *>(data.data()), data.size()};
}

const std::vector<Record> Samples{{1, 7, "first"}, {1, 300, ""}, {2, 7, "third record"}};

} // namespace

TEST_CASE("Records are found by type and id")
{
    std::string error;
    const auto database = TestDatabase("found", Samples).open(error);
    REQUIRE(database);

    CHECK(database->entries().size() == Samples.size());
    CHECK(database->entries(1).size() == 2);
    CHECK(database->entries(3).empty());
    for (const Record &sample : Samples) {
        const auto contents = database->read(sample.type, sample.id, error);
        REQUIRE(contents);
        CHECK(text(*contents) == sample.contents);
    }
    CHECK_FALSE(database->read(2, 300, error));
}

TEST_CASE("A record can continue in the next data file")
{
    const TestDatabase files("split", Samples);
    // Every split inside the last record, through its header and its contents.
    for (std::size_t split = files.positions.back(); split < files.data.size(); ++split) {
        std::string error;
        const auto database = files.open(error, split);
        REQUIRE(database);
        const auto contents = database->read(2, 7, error);
        REQUIRE(contents);
        CHECK(text(*contents) == "third record");
    }
}

TEST_CASE("A damaged index is refused")
{
    TestDatabase files("damaged-index", Samples);
    std::string error;

    SECTION("page loop")
    {
        putLittle(files.index, 3 * PageSize, PageSize);
    }
    SECTION("page outside the file")
    {
        putLittle(files.index, 3 * PageSize, 100 * PageSize);
    }
    SECTION("too many entries for a page")
    {
        putLittle(files.index, PageSize + 8, 0x0fff, 2);
        putLittle(files.index, PageSize + 10, 0xfff0, 2);
    }
    SECTION("entries out of order")
    {
        putBig(files.index, 2 * PageSize + 40, 7);
    }
    SECTION("impossible page size")
    {
        putLittle(files.index, 0x0c, 0);
    }
    SECTION("empty file")
    {
        files.index.clear();
    }

    CHECK_FALSE(files.open(error));
    CHECK_FALSE(error.empty());
}

TEST_CASE("A damaged record is refused and the others still work")
{
    TestDatabase files("damaged-record", Samples);
    const std::size_t position = files.positions.back();

    SECTION("marker")
    {
        files.data[position] = 0;
    }
    SECTION("size beyond the end of the data")
    {
        putLittle(files.data, position + 2, 0xffffffff);
        putLittle(files.data, position + 6, 0xffffffff);
        putLittle(files.data, position + 18, 0xffffffff - 12);
    }
    SECTION("size smaller than the key")
    {
        putLittle(files.data, position + 6, 3);
    }
    SECTION("another record's id")
    {
        putLittle(files.data, position + 14, 8);
    }
    SECTION("position outside the data")
    {
        putLittle(files.index, 3 * PageSize + 32, 0xfffffff0);
    }
    SECTION("cut off")
    {
        files.data.resize(files.data.size() - 1);
    }

    std::string error;
    const auto database = files.open(error);
    REQUIRE(database);
    CHECK_FALSE(database->read(2, 7, error));
    CHECK_FALSE(error.empty());
    CHECK(database->read(1, 7, error));
}

TEST_CASE("Missing files are reported")
{
    std::string error;
    CHECK_FALSE(ResourceDatabase::open(std::filesystem::path(TEST_FOLDER) / "nowhere", error));
    CHECK_FALSE(error.empty());
}

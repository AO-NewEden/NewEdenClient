// SPDX-License-Identifier: GPL-3.0-only
#include "texture_cache.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <fstream>
#include <future>

using namespace neweden;

namespace {

struct TestCache
{
    std::filesystem::path folder;
    TextureCache cache;
    TextureCache::Texture texture{1010006, 42};
    std::vector<std::byte> source{std::byte(1), std::byte(2), std::byte(3)};
    std::string error;
    int conversions = 0;

    explicit TestCache(const std::string &name)
        : folder(std::filesystem::path(TEST_FOLDER) / name), cache(folder)
    {
        std::filesystem::remove_all(folder);
    }

    std::vector<std::byte> load()
    {
        error.clear();
        return cache.load(texture, source, [this](std::string &) {
            ++conversions;
            return std::optional(TextureImage{8, 4, std::vector<std::byte>(8 * 4 * 4, source[0])});
        }, error);
    }

    std::size_t fileCount() const
    {
        std::size_t count = 0;
        for (const auto &entry : std::filesystem::recursive_directory_iterator(folder))
            count += entry.is_regular_file();
        return count;
    }
};

void replaceByte(const std::filesystem::path &path, std::streamoff position)
{
    std::fstream stream(path, std::ios::binary | std::ios::in | std::ios::out);
    stream.seekg(position);
    const int old = stream.get();
    stream.seekp(position);
    stream.put(char(old ^ 1));
    REQUIRE(stream.good());
}

} // namespace

TEST_CASE("Textures are converted once")
{
    TestCache test("cache-once");
    const auto first = test.load();
    REQUIRE_FALSE(first.empty());
    CHECK(test.error.empty());
    CHECK(test.load() == first);
    CHECK(test.conversions == 1);
    CHECK(test.fileCount() == 1);
    CHECK(std::filesystem::file_size(test.cache.filePath(test.texture)) == first.size());

    // Another client finds it too.
    const TextureCache other(test.folder);
    std::string error;
    const auto found = other.load(test.texture, test.source,
                                  [](std::string &) { return std::optional<TextureImage>(); },
                                  error);
    CHECK(found == first);
}

TEST_CASE("A changed source is converted again")
{
    TestCache test("cache-changed");
    const auto first = test.load();
    test.source[0] = std::byte(200);
    const auto second = test.load();
    CHECK(second != first);
    CHECK(test.conversions == 2);
    CHECK(test.load() == second);
    CHECK(test.conversions == 2);
    CHECK(test.fileCount() == 1);
}

TEST_CASE("Damaged cache files are replaced")
{
    TestCache test("cache-damaged");
    const auto first = test.load();
    const auto path = test.cache.filePath(test.texture);
    const auto size = std::streamoff(first.size());

    SECTION("changed anywhere that matters")
    {
        // The header, each of our notes, the format, and the first and last block.
        for (const std::streamoff position :
             {std::streamoff(0), std::streamoff(16), std::streamoff(32), std::streamoff(36),
              std::streamoff(40), std::streamoff(44), std::streamoff(48), std::streamoff(128),
              std::streamoff(148), size - 1}) {
            CAPTURE(position);
            const int before = test.conversions;
            replaceByte(path, position);
            CHECK(test.load() == first);
            CHECK(test.conversions == before + 1);
        }
    }
    SECTION("cut off")
    {
        for (const std::streamoff length : {size - 1, std::streamoff(100), std::streamoff(76),
                                            std::streamoff(10), std::streamoff(0)}) {
            CAPTURE(length);
            const int before = test.conversions;
            std::filesystem::resize_file(path, std::uintmax_t(length));
            CHECK(test.load() == first);
            CHECK(test.conversions == before + 1);
        }
    }
    CHECK(std::filesystem::file_size(path) == first.size());
    CHECK(test.fileCount() == 1);
}

TEST_CASE("Each use of a texture has its own file")
{
    TestCache test("cache-uses");
    test.load();
    test.texture.use = TextureUse::NormalMap;
    test.load();
    test.texture = {1010006, 42, TextureUse::Color, 128};
    test.load();
    test.texture = {1010004, 42};
    test.load();
    CHECK(test.conversions == 4);
    CHECK(test.fileCount() == 4);
}

TEST_CASE("Textures that can't be converted aren't kept")
{
    TestCache test("cache-unreadable");
    std::string error;
    CHECK(test.cache.load(test.texture, test.source, [](std::string &reason) {
        reason = "it's broken";
        return std::optional<TextureImage>();
    }, error).empty());
    CHECK(error == "it's broken");

    CHECK(test.cache.load(test.texture, test.source, [](std::string &) {
        return std::optional(TextureImage{8, 8, {}});
    }, error).empty());
    CHECK(error == "its size can't be used");
    CHECK_FALSE(std::filesystem::exists(test.cache.filePath(test.texture)));
}

TEST_CASE("Textures work even if they can't be saved")
{
    TestCache test("cache-blocked");
    std::filesystem::create_directories(test.folder.parent_path());
    std::ofstream(test.folder) << "a file where the folder should be";
    CHECK_FALSE(test.load().empty());
    CHECK_FALSE(test.error.empty());
    std::filesystem::remove(test.folder);

    // The folder works, but something is in the file's place.
    std::filesystem::create_directories(test.cache.filePath(test.texture) / "inside");
    CHECK_FALSE(test.load().empty());
    CHECK_FALSE(test.error.empty());
    CHECK(test.fileCount() == 0);
}

TEST_CASE("Installed textures are used first and never changed")
{
    TestCache installed("cache-installed");
    const auto expected = installed.load();
    const auto path = installed.cache.filePath(installed.texture);

    TestCache test("cache-own");
    test.cache = TextureCache(test.folder, installed.folder);
    CHECK(test.load() == expected);
    CHECK(test.conversions == 0);
    CHECK_FALSE(std::filesystem::exists(test.folder));

    // Damaged or outdated ones are converted into the cache instead.
    SECTION("damaged")
    {
        replaceByte(path, 200);
    }
    SECTION("outdated")
    {
        test.source[0] = std::byte(200);
    }
    SECTION("missing")
    {
        std::filesystem::remove(path);
    }
    const bool existed = std::filesystem::exists(path);
    const auto time = existed ? std::filesystem::last_write_time(path)
                              : std::filesystem::file_time_type();
    const auto converted = test.load();
    CHECK_FALSE(converted.empty());
    CHECK(test.load() == converted);
    CHECK(test.conversions == 1);
    CHECK(test.fileCount() == 1);
    CHECK(std::filesystem::exists(path) == existed);
    if (existed)
        CHECK(std::filesystem::last_write_time(path) == time);
}

TEST_CASE("Only old unfinished files are deleted")
{
    TestCache test("cache-leftovers");
    test.cache.removeLeftovers(); // there is no folder yet
    test.load();
    const auto texture = test.cache.filePath(test.texture);
    const auto fresh = texture.parent_path() / "1-color.dds.1-1.tmp";
    const auto old = texture.parent_path() / "2-color.dds.1-2.tmp";
    const auto longAgo = std::filesystem::file_time_type::clock::now() - std::chrono::hours(2);
    std::ofstream(fresh) << "being written";
    std::ofstream(old) << "left behind";
    std::filesystem::last_write_time(old, longAgo);
    std::filesystem::last_write_time(texture, longAgo);

    test.cache.removeLeftovers();
    CHECK(std::filesystem::exists(texture));
    CHECK(std::filesystem::exists(fresh));
    CHECK_FALSE(std::filesystem::exists(old));
}

TEST_CASE("Several threads can load the same texture")
{
    TestCache test("cache-threads");
    const auto load = [&test] {
        std::string error;
        return test.cache.load(test.texture, test.source, [](std::string &) {
            return std::optional(TextureImage{8, 4, std::vector<std::byte>(8 * 4 * 4)});
        }, error);
    };
    std::vector<std::future<std::vector<std::byte>>> results;
    for (int i = 0; i < 8; ++i)
        results.push_back(std::async(std::launch::async, load));
    const auto expected = load();
    CHECK_FALSE(expected.empty());
    for (auto &result : results)
        CHECK(result.get() == expected);
    CHECK(test.fileCount() == 1);
}

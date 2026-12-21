// SPDX-License-Identifier: GPL-3.0-only
#include "png_text.h"

#include <zlib.h>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <string>
#include <utility>

using namespace neweden;

namespace {

std::string number(std::uint32_t value)
{
    std::string result;
    for (const int shift : {24, 16, 8, 0})
        result += char(value >> shift & 0xff);
    return result;
}

std::string chunk(const std::string &type, const std::string &contents)
{
    const std::string checked = type + contents;
    return number(std::uint32_t(contents.size())) + checked
            + number(std::uint32_t(crc32_z(0, reinterpret_cast<const Bytef *>(checked.data()),
                                           checked.size())));
}

const std::string Signature = "\x89PNG\r\n\x1a\n";
const std::string Header = chunk("IHDR", number(1) + number(1) + std::string("\x08\x00\x00\x00\x00", 5));
const std::string Rest = chunk("IDAT", "any pixels") + chunk("IEND", "");

std::string add(const std::string &file, const std::vector<PngText> &texts)
{
    const std::vector<std::byte> result = addPngTexts(std::as_bytes(std::span(file)), texts);
    return {reinterpret_cast<const char *>(result.data()), result.size()};
}

} // namespace

TEST_CASE("Texts go into a PNG file and leave the rest as it is")
{
    const std::string text = chunk("tEXt", std::string("Coordinates") + '\0' + "586.2, 826.7");
    const std::string other = chunk("tEXt", std::string("Elevation") + '\0' + "31.6");
    CHECK(add(Signature + Header + Rest,
              {{"Coordinates", "586.2, 826.7"}, {"Elevation", "31.6"}})
          == Signature + Header + text + other + Rest);
    CHECK(add(Signature + Header + Rest, {}) == Signature + Header + Rest);
}

TEST_CASE("Texts aren't added to something else")
{
    CHECK(add("", {{"Elevation", "31.6"}}).empty());
    CHECK(add(Signature, {{"Elevation", "31.6"}}).empty());
    CHECK(add(std::string(100, 'x'), {{"Elevation", "31.6"}}).empty());
}

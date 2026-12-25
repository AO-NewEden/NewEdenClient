// SPDX-License-Identifier: GPL-3.0-only
#include "name_table.h"

#include "byte_reader.h"
#include "playfield_ground.h"

#include <algorithm>

namespace neweden {

namespace {

constexpr std::size_t RecordHeaderSize = 12; // type, id, version

bool isPlain(char character)
{
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z')
            || (character >= '0' && character <= '9') || character == '-' || character == '_';
}

} // namespace

std::optional<NameTable> readNameTable(std::span<const std::byte> record, std::string &error)
{
    ByteReader reader(record);
    reader.take(RecordHeaderSize);
    NameTable result;
    const std::uint32_t types = reader.number(4);
    for (std::uint32_t t = 0; t < types && !reader.failed(); ++t) {
        const std::uint32_t type = reader.number(4);
        const std::uint32_t count = reader.number(4);
        for (std::uint32_t i = 0; i < count && !reader.failed(); ++i) {
            const std::uint32_t id = reader.number(4);
            const auto bytes = reader.take(reader.number(4));
            std::string name;
            for (const std::byte byte : bytes) {
                if (byte == std::byte(0)) // it ends the name, and counts in its length
                    break;
                name += char(byte);
            }
            result.names.insert_or_assign({type, id}, std::move(name));
        }
    }
    if (reader.failed()) {
        error = "its list of names is cut off";
        return std::nullopt;
    }
    return result;
}

std::string plainName(const NameTable &table, std::uint32_t type, std::uint32_t id)
{
    const auto found = table.names.find({type, id});
    std::string name = found == table.names.end() ? std::string() : found->second;
    name = name.substr(0, name.rfind('.'));
    std::ranges::replace_if(name, [](char character) { return !isPlain(character); }, '_');
    return name.empty() ? "unnamed" : name;
}

std::vector<PlacedName> placedNames(std::span<const PlacedObject> objects, const NameTable &table)
{
    std::vector<PlacedName> result;
    result.reserve(objects.size());
    std::map<std::uint32_t, std::size_t> counts; // of each model's objects so far
    for (const PlacedObject &object : objects) {
        const std::string model = plainName(table, RecordType::Model, object.model);
        result.push_back({model + " " + std::to_string(object.model),
                          model + " " + std::to_string(++counts[object.model])});
    }
    return result;
}

} // namespace neweden

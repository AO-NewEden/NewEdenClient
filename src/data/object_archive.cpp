// SPDX-License-Identifier: GPL-3.0-only
// The format was worked out by Modern Anarchy Online (see THIRD-PARTY-NOTICES.md).
//
// An archive has a version, a list of symbols, the number of objects, and then the root and every
// object, each with its size in front. A symbol is a prefix and a name, both ending with a zero. An
// object has a version, the number of its fields, and the fields: a symbol, a type, the size of one
// value, the size of all values, and the values.
#include "object_archive.h"

#include "byte_reader.h"
#include "little_endian.h"

#include <algorithm>

namespace neweden {

namespace {

constexpr std::uint32_t KnownVersion = 1;
constexpr std::string_view ClassField = "__class_id__"; // the symbol that names the object's class

struct Symbol
{
    std::string_view prefix;
    std::string_view name;
};

std::string_view toText(std::span<const std::byte> bytes)
{
    return {reinterpret_cast<const char *>(bytes.data()), bytes.size()};
}

std::string_view readText(ByteReader &reader)
{
    const std::size_t length = toText(reader.rest()).find('\0');
    if (length == std::string_view::npos) {
        reader.fail();
        return {};
    }
    return toText(reader.take(length + 1)).substr(0, length);
}

// The first bits tell how many bytes the index has. Unlike everything else, its high byte comes
// first.
std::uint32_t readSymbolIndex(ByteReader &reader)
{
    const std::uint32_t first = reader.number(1);
    if (first < 0x80)
        return first;
    std::uint32_t index = first & 0x3f;
    for (int more = first < 0xc0 ? 1 : 3; more > 0; --more)
        index = index << 8 | reader.number(1);
    return index;
}

bool hasWholeValues(const ObjectArchive::Field &field)
{
    if (field.valueSize > 0)
        return field.data.size() % field.valueSize == 0;
    ByteReader reader(field.data);
    while (!reader.failed() && !reader.isAtEnd())
        reader.take(reader.number(4));
    return !reader.failed();
}

// Returns false if it's damaged.
bool readObject(std::span<const std::byte> data, const std::vector<Symbol> &symbols,
                ObjectArchive::Object &object)
{
    ByteReader reader(data);
    if (reader.number(4) != KnownVersion)
        return false;
    const std::uint32_t count = reader.number(4);
    for (std::uint32_t i = 0; i < count && !reader.failed(); ++i) {
        const std::uint32_t symbol = readSymbolIndex(reader);
        if (symbol >= symbols.size())
            return false;
        ObjectArchive::Field field;
        field.prefix = symbols[symbol].prefix;
        field.name = symbols[symbol].name;
        field.type = ObjectArchive::Type(reader.number(4));
        field.valueSize = reader.number(4);
        const std::uint32_t size = reader.number(4);
        field.data = reader.take(size);
        if (!hasWholeValues(field))
            return false;
        object.fields.push_back(field);
    }
    if (reader.failed())
        return false;

    const std::int32_t classSymbol = object.integer(ClassField, -1);
    if (classSymbol >= 0 && std::size_t(classSymbol) < symbols.size())
        object.className = symbols[std::size_t(classSymbol)].name;
    return true;
}

} // namespace

std::vector<std::span<const std::byte>> ObjectArchive::Field::values() const
{
    std::vector<std::span<const std::byte>> result;
    ByteReader reader(data);
    while (!reader.failed() && !reader.isAtEnd())
        result.push_back(reader.take(valueSize > 0 ? valueSize : reader.number(4)));
    return result;
}

const ObjectArchive::Field *ObjectArchive::Object::field(std::string_view name) const
{
    const auto found = std::ranges::find(fields, name, &Field::name);
    return found == fields.end() ? nullptr : &*found;
}

std::vector<std::int32_t> ObjectArchive::Object::integers(std::string_view name) const
{
    const Field *found = field(name);
    if (!found || (found->type != Type::Int32 && found->type != Type::Object))
        return {};
    std::vector<std::int32_t> result;
    for (std::size_t i = 0; i + 4 <= found->data.size(); i += 4)
        result.push_back(std::int32_t(little32(found->data, i)));
    return result;
}

std::vector<float> ObjectArchive::Object::reals(std::string_view name) const
{
    const Field *found = field(name);
    if (!found)
        return {};
    switch (found->type) {
    case Type::Float:
    case Type::Vector3:
    case Type::Quaternion:
    case Type::Matrix4:
    case Type::Color:
        break;
    default:
        return {};
    }
    std::vector<float> result;
    ByteReader reader(found->data);
    for (std::size_t i = 0; i + 4 <= found->data.size(); i += 4)
        result.push_back(reader.real());
    return result;
}

std::vector<std::span<const std::byte>> ObjectArchive::Object::data(std::string_view name) const
{
    const Field *found = field(name);
    if (!found || found->type != Type::Data)
        return {};
    return found->values();
}

std::vector<std::string_view> ObjectArchive::Object::texts(std::string_view name) const
{
    const Field *found = field(name);
    if (!found || found->type != Type::Text)
        return {};
    std::vector<std::string_view> result;
    for (const auto value : found->values()) {
        const std::string_view text = toText(value);
        result.push_back(text.substr(0, text.find('\0')));
    }
    return result;
}

std::int32_t ObjectArchive::Object::integer(std::string_view name, std::int32_t otherwise) const
{
    const auto values = integers(name);
    return values.empty() ? otherwise : values.front();
}

std::optional<ObjectArchive> ObjectArchive::read(std::span<const std::byte> data,
                                                 std::string &error)
{
    const auto damaged = [&error](const char *reason) {
        error = std::string("the object archive is damaged: ") + reason;
        return std::nullopt;
    };

    ByteReader reader(data);
    if (reader.number(4) != KnownVersion) {
        error = "the object archive has an unknown format";
        return std::nullopt;
    }

    std::vector<Symbol> symbols;
    const std::uint32_t symbolCount = reader.number(4);
    for (std::uint32_t i = 0; i < symbolCount && !reader.failed(); ++i) {
        const std::string_view prefix = readText(reader);
        symbols.push_back({prefix, readText(reader)});
    }
    const std::uint32_t objectCount = reader.number(4);
    if (reader.failed())
        return damaged("its symbols are cut off");

    ObjectArchive archive;
    const auto next = [&](Object &object) {
        const std::uint32_t size = reader.number(4);
        const auto contents = reader.take(size);
        return !reader.failed() && readObject(contents, symbols, object);
    };
    if (!next(archive.m_root))
        return damaged("its root can't be read");
    for (std::uint32_t i = 0; i < objectCount; ++i) {
        if (!next(archive.m_objects.emplace_back()))
            return damaged("an object can't be read");
    }
    archive.m_size = data.size() - reader.rest().size();
    return archive;
}

const ObjectArchive::Object *ObjectArchive::object(std::int32_t index) const
{
    return index >= 0 && std::size_t(index) < m_objects.size() ? &m_objects[std::size_t(index)]
                                                               : nullptr;
}

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace neweden {

// Objects that refer to each other, each with named fields. The original game stores models and much
// else this way.
//
// Nothing is copied: everything points into the data it was read from, so keep that.
class ObjectArchive
{
public:
    enum class Type : std::uint32_t {
        Bool = 0,
        Int16 = 2,
        Int32 = 3,
        Message = 5,
        Text = 6,
        Data = 9,
        Float = 10,
        Vector3 = 12,
        Quaternion = 13,
        Matrix4 = 15,
        Color = 16,
        Object = 17, // the index of another object
    };

    struct Field
    {
        std::string_view prefix; // tells apart fields that have the same name
        std::string_view name;
        Type type = Type::Data;
        std::uint32_t valueSize = 0; // 0 if every value starts with its own size
        std::span<const std::byte> data;

        std::vector<std::span<const std::byte>> values() const;
    };

    struct Object
    {
        std::string_view className; // empty for the root
        std::vector<Field> fields;

        // The first field with this name, or null.
        const Field *field(std::string_view name) const;

        // The values of the first field with this name. Empty if it's missing or has another type.
        std::vector<std::int32_t> integers(std::string_view name) const; // and indices of objects
        std::vector<float> reals(std::string_view name) const; // the parts of vectors one by one
        std::vector<std::span<const std::byte>> data(std::string_view name) const;
        std::vector<std::string_view> texts(std::string_view name) const;

        // The first of them, or the other value.
        std::int32_t integer(std::string_view name, std::int32_t otherwise = 0) const;
    };

    // Returns nothing and sets error if it's damaged. More data may follow the archive.
    static std::optional<ObjectArchive> read(std::span<const std::byte> data, std::string &error);

    const Object &root() const { return m_root; }
    std::span<const Object> objects() const { return m_objects; }
    const Object *object(std::int32_t index) const; // null if there is no such object
    std::size_t size() const { return m_size; } // of the archive, in bytes

private:
    ObjectArchive() = default;

    Object m_root;
    std::vector<Object> m_objects;
    std::size_t m_size = 0;
};

} // namespace neweden

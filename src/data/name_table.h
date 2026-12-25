// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "placed_objects.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace neweden {

// The original's own file names of its models, characters, animations and more, such as
// "midtech_building2.abiff".
struct NameTable
{
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::string> names; // by record type and id
};

// Takes the contents of the NameTable record. Returns nothing and sets error if it's damaged.
std::optional<NameTable> readNameTable(std::span<const std::byte> record, std::string &error);

// The record's name for people, and for nodes in Godot's editor: without the file's ending, and with
// "_" for everything but letters, digits, "-" and "_". A record without a name is called "unnamed".
std::string plainName(const NameTable &table, std::uint32_t type, std::uint32_t id);

// What an object's node in a playfield's scene is called, and the node above it, which holds all
// objects with the same model.
struct PlacedName
{
    std::string group; // the model's name and number
    std::string name; // the model's name, and which of the group's objects it is, from 1
};

// The names of a playfield's objects, given all of them in the order of its file. People's changes to
// the scene are kept by these names, so the same file must always lead to the same ones.
std::vector<PlacedName> placedNames(std::span<const PlacedObject> objects, const NameTable &table);

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/variant/string.hpp>

#include <cstdint>
#include <filesystem>
#include <map>
#include <set>

namespace neweden {

// Where the importer's files go. In the project's folder they are written at their own places in
// res://. An exported client can't write there: it gets packages in the player's data folder instead,
// one for each playfield with all that the playfield uses, and one for the sky. Its files are written
// beside them first, and refer to each other by their places in res://, where they are found once
// addPackages() has added the package.
class ImportFiles
{
public:
    ImportFiles() = default;
    ImportFiles(const ImportFiles &) = delete;
    ImportFiles &operator=(const ImportFiles &) = delete;
    ~ImportFiles();

    // The functions that return a string return what went wrong, or nothing.

    // Has to be called first.
    godot::String prepare();
    bool makesPackages() const { return !m_folder.is_empty(); }

    // These take the file's place in res://. onDisk() is where it's written.
    std::filesystem::path onDisk(const godot::String &path) const;
    godot::String makeFolder(const godot::String &path) const;
    godot::String save(const godot::Ref<godot::Resource> &resource, const godot::String &path);
    godot::Ref<godot::Resource> load(const godot::String &path);

    // To be called when all of a playfield's files, or the sky's, are written. In the project's folder
    // there's nothing left to do then.
    godot::String finishPlayfield(std::uint32_t playfield);
    godot::String finishSky();
    // Lets go of what is loaded, as when a playfield couldn't be imported.
    void release() { m_loaded.clear(); }

private:
    godot::String fileOf(const godot::String &path) const;
    void collect(const godot::String &path, std::set<godot::String> &found) const;
    godot::String pack(const std::set<godot::String> &files, const godot::String &package) const;

    godot::String m_folder; // where a package's files are written first; empty in the project's folder
    // By their places in res://. Godot finds them there for as long as they are loaded.
    std::map<godot::String, godot::Ref<godot::Resource>> m_loaded;
};

// Adds the playfield's package and the sky's to res://, if this is an exported client and they exist.
void addPackages(std::uint32_t playfield);

} // namespace neweden

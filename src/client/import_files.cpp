// SPDX-License-Identifier: GPL-3.0-only
#include "import_files.h"

#include "playfield_scene.h"

#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/pck_packer.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/resource_saver.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <system_error>

namespace neweden {

namespace {

std::filesystem::path toPath(const godot::String &path)
{
    return reinterpret_cast<const char8_t *>(path.utf8().get_data());
}

// Whether res:// is the project's folder, rather than what was exported into the client.
bool isProjectFolder()
{
    const std::filesystem::path project = toPath(
            godot::ProjectSettings::get_singleton()->globalize_path("res://project.godot"));
    std::error_code ignored;
    return project.is_absolute() && std::filesystem::exists(project, ignored);
}

godot::String dataFolder()
{
    return godot::OS::get_singleton()->get_data_dir().path_join("NewEdenClient");
}

godot::String playfieldPackage(std::uint32_t playfield)
{
    return dataFolder().path_join(godot::vformat("playfields/%d.pck", playfield));
}

godot::String skyPackage()
{
    return dataFolder().path_join("sky.pck");
}

} // namespace

ImportFiles::~ImportFiles()
{
    std::error_code ignored;
    if (makesPackages())
        std::filesystem::remove_all(toPath(m_folder), ignored);
}

godot::String ImportFiles::prepare()
{
    if (isProjectFolder())
        return {};
    const godot::String folder = dataFolder().path_join("importing");
    std::error_code error; // what an import that was stopped has left
    std::filesystem::remove_all(toPath(folder), error);
    if (error)
        return godot::vformat("Can't empty the folder %s", folder);
    m_folder = folder;
    for (const godot::String &made : {m_folder, playfieldPackage(0).get_base_dir()}) {
        if (godot::DirAccess::make_dir_recursive_absolute(made) != godot::OK)
            return godot::vformat("Can't make the folder %s", made);
    }
    return {};
}

godot::String ImportFiles::fileOf(const godot::String &path) const
{
    return makesPackages() ? m_folder.path_join(path.trim_prefix("res://")) : path;
}

std::filesystem::path ImportFiles::onDisk(const godot::String &path) const
{
    return toPath(godot::ProjectSettings::get_singleton()->globalize_path(fileOf(path)));
}

godot::String ImportFiles::makeFolder(const godot::String &path) const
{
    if (godot::DirAccess::make_dir_recursive_absolute(fileOf(path)) != godot::OK)
        return godot::vformat("Can't make the folder %s", fileOf(path));
    return {};
}

// Under the resource's path, so that what uses it only refers to that.
godot::String ImportFiles::save(const godot::Ref<godot::Resource> &resource,
                                const godot::String &path)
{
    using Saver = godot::ResourceSaver;
    resource->take_over_path(path); // an earlier one may still be loaded
    if (Saver::get_singleton()->save(resource, fileOf(path), Saver::FLAG_COMPRESS) != godot::OK)
        return godot::vformat("Can't write %s", fileOf(path));
    if (makesPackages())
        m_loaded[path] = resource;
    return {};
}

godot::Ref<godot::Resource> ImportFiles::load(const godot::String &path)
{
    auto *loader = godot::ResourceLoader::get_singleton();
    if (!makesPackages())
        return loader->load(path);
    godot::Ref<godot::Resource> &loaded = m_loaded[path];
    if (loaded.is_null()) {
        loaded = loader->load(fileOf(path));
        if (loaded.is_valid())
            loaded->take_over_path(path);
    }
    return loaded;
}

// The file and all that it uses, as far as the importer wrote it. The rest is in the client.
void ImportFiles::collect(const godot::String &path, std::set<godot::String> &found) const
{
    if (found.contains(path) || !godot::FileAccess::file_exists(fileOf(path)))
        return;
    found.insert(path);
    for (const godot::String &used :
         godot::ResourceLoader::get_singleton()->get_dependencies(fileOf(path))) {
        // Either the path, or a number, the type and the path with "::" between them.
        const godot::String other = used.get_slice("::", used.get_slice_count("::") - 1);
        if (other.begins_with("res://"))
            collect(other, found);
    }
}

// Takes the place of an earlier package only once it's complete.
godot::String ImportFiles::pack(const std::set<godot::String> &files,
                                const godot::String &package) const
{
    const godot::String unfinished = m_folder.path_join("unfinished.pck");
    godot::Ref<godot::PCKPacker> packer;
    packer.instantiate();
    bool isWritten = packer->pck_start(unfinished) == godot::OK;
    std::uintmax_t size = 0;
    std::error_code error;
    for (const godot::String &path : files) {
        isWritten = isWritten && packer->add_file(path, fileOf(path)) == godot::OK;
        size += std::filesystem::file_size(onDisk(path), error);
        isWritten = isWritten && !error;
    }
    isWritten = isWritten && packer->flush() == godot::OK;
    packer.unref(); // closes the file
    // Godot doesn't say when the disk is full.
    isWritten = isWritten && std::filesystem::file_size(toPath(unfinished), error) >= size && !error;
    if (isWritten)
        std::filesystem::rename(toPath(unfinished), toPath(package), error);
    if (!isWritten || error)
        return godot::vformat("Can't write %s", package);
    return {};
}

godot::String ImportFiles::finishPlayfield(std::uint32_t playfield)
{
    release();
    if (!makesPackages())
        return {};
    std::set<godot::String> files;
    collect(sceneryScene(playfield), files);
    collect(playfieldScene(playfield), files); // only there if the client has none
    const godot::String package = playfieldPackage(playfield);
    const godot::String problem = pack(files, package);
    // Other playfields use the same textures and models, but not the rest.
    std::error_code ignored;
    for (const godot::String &path : files) {
        if (!path.begins_with("res://imported/textures/")
            && !path.begins_with("res://imported/models/"))
            std::filesystem::remove(onDisk(path), ignored);
    }
    if (problem.is_empty())
        godot::UtilityFunctions::print(godot::vformat("Made %s", package));
    return problem;
}

godot::String ImportFiles::finishSky()
{
    release();
    if (!makesPackages())
        return {};
    std::set<godot::String> files;
    collect(SkyStars, files);
    collect(SkyMoon, files);
    return files.empty() ? godot::String() : pack(files, skyPackage());
}

void addPackages(std::uint32_t playfield)
{
    if (isProjectFolder())
        return; // its own files are newer, and a package would hide them
    for (const godot::String &package : {playfieldPackage(playfield), skyPackage()}) {
        // What the client has itself is never replaced.
        if (godot::FileAccess::file_exists(package)
            && !godot::ProjectSettings::get_singleton()->load_resource_pack(package, false))
            godot::UtilityFunctions::push_warning(
                    godot::vformat("%s can't be opened. Import the playfield again.", package));
    }
}

} // namespace neweden

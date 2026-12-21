// SPDX-License-Identifier: GPL-3.0-only
// Lists what a game installation's resource database contains, and can check every record.
#include "biome.h"
#include "model.h"
#include "placed_objects.h"
#include "playfield_ground.h"
#include "playfield_water.h"
#include "resource_database.h"
#include "sea_map.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>

namespace {

using neweden::ResourceDatabase;

void listTypes(const ResourceDatabase &database)
{
    auto rest = database.entries();
    while (!rest.empty()) {
        const std::uint32_t type = rest.front().type;
        const auto records = database.entries(type);
        std::cout << type << ": " << records.size() << " records\n";
        rest = rest.subspan(records.size());
    }
    std::cout << "Total: " << database.entries().size() << " records\n";
}

std::size_t verifyRecords(const ResourceDatabase &database)
{
    std::size_t damaged = 0;
    std::string error;
    std::size_t models = 0;
    for (const auto &entry : database.entries()) {
        const auto record = database.read(entry.type, entry.id, error);
        if (!record) {
            std::cerr << error << '\n';
            ++damaged;
        } else if (entry.type == neweden::RecordType::Model
                   || entry.type == neweden::RecordType::LowDetailModel) {
            if (neweden::readModel(*record, error)) {
                ++models;
            } else {
                std::cerr << entry.type << ':' << entry.id << ": " << error << '\n';
                ++damaged;
            }
        }
    }
    std::cout << "Readable models: " << models << "\nDamaged: " << damaged << " records\n";
    return damaged;
}

// The objects placed in an outdoor playfield. Folder is the database's; their files are beside it.
std::optional<neweden::PlacedObjects> readObjects(const std::filesystem::path &folder,
                                                  std::uint32_t playfield, std::string &error)
{
    const auto path = folder / ".." / "statels" / (std::to_string(playfield) + ".pf");
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        error = "it has no file with object placements";
        return std::nullopt;
    }
    const std::string file{std::istreambuf_iterator<char>(stream), {}};
    return neweden::readPlacedObjects(std::as_bytes(std::span(file)), error);
}

// Lists every playfield with ground: its id, name, size, heights, liquids, objects and lights.
// Returns how many are damaged.
std::size_t listPlayfields(const ResourceDatabase &database, const std::filesystem::path &folder)
{
    std::size_t withoutObjects = 0;
    std::size_t readable = 0;
    std::size_t unknown = 0;
    std::size_t damaged = 0;
    for (const auto &entry : database.entries(neweden::RecordType::Ground)) {
        std::string error;
        const auto record = database.read(entry.type, entry.id, error);
        if (record && !neweden::isKnownGroundFormat(*record)) {
            ++unknown;
            continue;
        }
        const auto ground = record ? neweden::readPlayfieldGround(*record, error) : std::nullopt;
        if (!ground) {
            std::cerr << entry.id << ": " << error << '\n';
            ++damaged;
            continue;
        }

        const auto playfield = database.read(neweden::RecordType::Playfield, entry.id, error);
        const auto name = playfield ? neweden::readPlayfieldName(*playfield, error) : std::nullopt;
        const auto water = playfield ? neweden::readPlayfieldWater(*playfield, error) : std::nullopt;
        if (!name || !water) {
            std::cerr << entry.id << ": " << error << '\n';
            ++damaged;
            continue;
        }

        std::map<std::uint32_t, std::size_t> liquids;
        for (const auto &triangle : *water)
            ++liquids[triangle.type];

        const auto [lowest, highest] = std::ranges::minmax(ground->heights);
        std::cout << entry.id << '\t' << *name << '\t' << ground->cellsAcross * ground->cellSize
                  << " x " << ground->cellsDown * ground->cellSize << " m\theights " << lowest
                  << " to " << highest << "\t" << ground->tileTextures.size() << " tiles";
        for (const auto &[type, triangles] : liquids)
            std::cout << "\tliquid " << type << ": " << triangles << " triangles";
        if (!neweden::isInland(entry.id) && !neweden::findSea(*ground, *water).points.empty())
            std::cout << "\tsea";
        const auto objects = readObjects(folder, entry.id, error);
        if (objects) {
            std::set<std::uint32_t> models;
            for (const auto &object : objects->objects)
                models.insert(object.model);
            std::cout << '\t' << objects->objects.size() << " objects of " << models.size()
                      << " models\t" << objects->lights.size() << " lights";
        }
        std::cout << '\n';
        if (!objects) {
            std::cerr << entry.id << ": " << error << '\n';
            ++withoutObjects;
        }
        ++readable;
    }
    std::cout << "Ground: " << readable << " readable, " << unknown << " in an unknown format, "
              << damaged << " damaged\nWithout readable objects: " << withoutObjects << '\n';
    return damaged;
}

} // namespace

int main(int argc, char **argv)
{
    const std::string_view option = argc == 3 ? argv[2] : "";
    if (argc < 2 || argc > 3 || (argc == 3 && option != "--verify" && option != "--playfields")) {
        std::cerr << "Usage: rdbinfo <folder with ResourceDatabase.idx> [--verify|--playfields]\n";
        return 2;
    }

    std::string error;
    const auto database = ResourceDatabase::open(argv[1], error);
    if (!database) {
        std::cerr << "Can't read the database: " << error << '\n';
        return 1;
    }

    if (option == "--playfields")
        return listPlayfields(*database, argv[1]) == 0 ? 0 : 1;

    listTypes(*database);
    if (option == "--verify")
        return verifyRecords(*database) == 0 ? 0 : 1;
    return 0;
}

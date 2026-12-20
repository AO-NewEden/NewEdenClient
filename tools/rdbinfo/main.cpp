// SPDX-License-Identifier: GPL-3.0-only
// Lists what a game installation's resource database contains, and can check every record.
#include "playfield_ground.h"
#include "resource_database.h"

#include <algorithm>
#include <cstdint>
#include <iostream>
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
    for (const auto &entry : database.entries()) {
        if (!database.read(entry.type, entry.id, error)) {
            std::cerr << error << '\n';
            ++damaged;
        }
    }
    std::cout << "Damaged: " << damaged << " records\n";
    return damaged;
}

// Lists every playfield with ground: its id, name, size and heights. Returns how many are damaged.
std::size_t listPlayfields(const ResourceDatabase &database)
{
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

        std::string name = "(no name)";
        if (const auto playfield = database.read(neweden::RecordType::Playfield, entry.id, error))
            name = neweden::readPlayfieldName(*playfield, error).value_or(name);

        const auto [lowest, highest] = std::ranges::minmax(ground->heights);
        std::cout << entry.id << '\t' << name << '\t' << ground->cellsAcross * ground->cellSize
                  << " x " << ground->cellsDown * ground->cellSize << " m\theights " << lowest
                  << " to " << highest << "\t" << ground->tileTextures.size() << " tiles\n";
        ++readable;
    }
    std::cout << "Ground: " << readable << " readable, " << unknown << " in an unknown format, "
              << damaged << " damaged\n";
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
        return listPlayfields(*database) == 0 ? 0 : 1;

    listTypes(*database);
    if (option == "--verify")
        return verifyRecords(*database) == 0 ? 0 : 1;
    return 0;
}

// SPDX-License-Identifier: MIT
// Lists what a game installation's resource database contains, and can check every record.
#include "resource_database.h"

#include <cstdint>
#include <iostream>
#include <string>
#include <string_view>

int main(int argc, char **argv)
{
    const bool verify = argc == 3 && std::string_view(argv[2]) == "--verify";
    if (argc != 2 && !verify) {
        std::cerr << "Usage: rdbinfo <folder with ResourceDatabase.idx> [--verify]\n";
        return 2;
    }

    std::string error;
    const auto database = neweden::ResourceDatabase::open(argv[1], error);
    if (!database) {
        std::cerr << "Can't read the database: " << error << '\n';
        return 1;
    }

    auto rest = database->entries();
    while (!rest.empty()) {
        const std::uint32_t type = rest.front().type;
        const auto records = database->entries(type);
        std::cout << type << ": " << records.size() << " records\n";
        rest = rest.subspan(records.size());
    }
    std::cout << "Total: " << database->entries().size() << " records\n";

    if (!verify)
        return 0;

    std::size_t damaged = 0;
    for (const auto &entry : database->entries()) {
        if (!database->read(entry.type, entry.id, error)) {
            std::cerr << error << '\n';
            ++damaged;
        }
    }
    std::cout << "Damaged: " << damaged << " records\n";
    return damaged == 0 ? 0 : 1;
}

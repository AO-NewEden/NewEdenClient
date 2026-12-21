// SPDX-License-Identifier: GPL-3.0-only
#include "misplaced.h"

#include <algorithm>
#include <cmath>
#include <locale>
#include <sstream>

namespace neweden {

namespace {

constexpr float Near = 0.5f; // metres

} // namespace

std::optional<std::vector<Misplaced>> readMisplaced(std::string_view text, std::string &error)
{
    std::vector<Misplaced> result;
    std::istringstream lines{std::string(text)};
    std::string line;
    for (int number = 1; std::getline(lines, line); ++number) {
        std::istringstream words(line);
        words.imbue(std::locale::classic()); // decimal points in every language
        std::string action;
        if (!(words >> action) || action.front() == '#')
            continue;
        Misplaced object;
        std::string at;
        std::string more;
        auto &[x, y, z] = object.position;
        if (action != "remove" || !(words >> object.model >> at >> x >> y >> z) || at != "at"
            || words >> more) {
            error = "line " + std::to_string(number) + " isn't \"remove <model> at <x> <y> <z>\"";
            return std::nullopt;
        }
        result.push_back(object);
    }
    return result;
}

void removeMisplaced(std::span<const Misplaced> misplaced, std::vector<PlacedObject> &objects)
{
    std::erase_if(objects, [&](const PlacedObject &object) {
        return std::ranges::any_of(misplaced, [&](const Misplaced &wrong) {
            return wrong.model == object.model
                    && std::hypot(object.position[0] - wrong.position[0],
                                  object.position[1] - wrong.position[1],
                                  object.position[2] - wrong.position[2])
                            < Near;
        });
    });
}

} // namespace neweden

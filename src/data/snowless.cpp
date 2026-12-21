// SPDX-License-Identifier: GPL-3.0-only
#include "snowless.h"

#include <locale>
#include <sstream>

namespace neweden {

std::optional<std::vector<std::uint32_t>> readSnowless(std::string_view text, std::string &error)
{
    std::vector<std::uint32_t> result;
    std::istringstream lines{std::string(text)};
    std::string line;
    for (int number = 1; std::getline(lines, line); ++number) {
        line = line.substr(0, line.find('#'));
        std::istringstream words(line);
        words.imbue(std::locale::classic());
        std::string action;
        if (!(words >> action))
            continue;
        std::uint32_t playfield = 0;
        std::string more;
        if (action != "no-snow" || !(words >> playfield) || words >> more) {
            error = "line " + std::to_string(number) + " isn't \"no-snow <playfield>\"";
            return std::nullopt;
        }
        result.push_back(playfield);
    }
    return result;
}

} // namespace neweden

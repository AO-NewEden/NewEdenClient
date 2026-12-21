// SPDX-License-Identifier: GPL-3.0-only
#include "model_changes.h"

#include <locale>
#include <sstream>

namespace neweden {

std::optional<ModelChanges> readModelChanges(std::string_view text, std::string &error)
{
    ModelChanges result;
    std::istringstream lines{std::string(text)};
    std::string line;
    for (int number = 1; std::getline(lines, line); ++number) {
        std::istringstream words(line);
        words.imbue(std::locale::classic());
        std::string action;
        if (!(words >> action) || action.front() == '#')
            continue;
        std::string word;
        std::string more;
        if (action == "glow") {
            std::uint32_t texture = 0;
            if (!(words >> word >> texture) || word != "texture" || words >> more) {
                error = "line " + std::to_string(number) + " isn't \"glow texture <texture>\"";
                return std::nullopt;
            }
            result.glowingTextures.push_back(texture);
            continue;
        }
        PartChange change;
        change.kind = action == "one-sided" ? PartChange::Kind::OneSided
                                            : PartChange::Kind::Separate;
        if ((action != "separate" && action != "one-sided")
            || !(words >> change.model >> word >> change.part) || word != "part" || words >> more) {
            error = "line " + std::to_string(number)
                    + " isn't \"separate <model> part <part>\", \"one-sided <model> part <part>\""
                      " or \"glow texture <texture>\"";
            return std::nullopt;
        }
        result.parts.push_back(change);
    }
    return result;
}

void applyModelChanges(std::span<const PartChange> changes, std::uint32_t id, Model &model)
{
    for (const PartChange &change : changes) {
        if (change.model != id || change.part >= model.parts.size())
            continue;
        Model::Part &part = model.parts[change.part];
        part.isSeparate = true;
        if (change.kind == PartChange::Kind::OneSided)
            part.isOneSided = true;
    }
}

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#include "object_textures.h"

#include "dds_image.h"
#include "original_texture.h"
#include "playfield_ground.h"
#include "resource_database.h"

#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <utility>

namespace neweden {

ObjectTextures::ObjectTextures(std::shared_ptr<const ResourceDatabase> database,
                               TextureCache cache, std::vector<std::uint32_t> ids)
    : m_database(std::move(database))
    , m_cache(std::move(cache))
    , m_ids(std::move(ids))
    , m_loaded(m_ids.size())
    , m_work(m_ids.size(), [this](std::size_t i) {
        Loaded &loaded = m_loaded[i];
        const auto file = loadOriginalTexture(*m_database, m_cache, RecordType::ObjectTexture,
                                              m_ids[i], loaded.problem);
        if (file.empty())
            return;
        loaded.image = openDds(file);
        if (loaded.image.is_null())
            loaded.problem = "Godot can't read its converted image";
    })
{
}

std::unordered_map<std::uint32_t, godot::Ref<godot::Texture2D>> ObjectTextures::textures() const
{
    std::unordered_map<std::uint32_t, godot::Ref<godot::Texture2D>> result;
    godot::Ref<godot::Texture2D> pink;
    std::string notKept; // why, for the last texture that couldn't be
    for (std::size_t i = 0; i < m_ids.size(); ++i) {
        const Loaded &loaded = m_loaded[i];
        if (loaded.image.is_valid()) {
            result[m_ids[i]] = godot::ImageTexture::create_from_image(loaded.image);
            if (!loaded.problem.empty())
                notKept = loaded.problem;
            continue;
        }
        godot::UtilityFunctions::push_warning(
                godot::vformat("Object texture %d can't be used: ", m_ids[i])
                + godot::String::utf8(loaded.problem.c_str()));
        if (pink.is_null())
            pink = godot::ImageTexture::create_from_image(createPinkImage({4, 4}));
        result[m_ids[i]] = pink;
    }
    // Once is enough: a full disk affects every texture.
    if (!notKept.empty())
        godot::UtilityFunctions::push_warning(
                "Converted object textures can't be kept, so they will be converted again next "
                "time: "
                + godot::String::utf8(notKept.c_str()));
    return result;
}

} // namespace neweden

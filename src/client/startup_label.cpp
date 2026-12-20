// SPDX-License-Identifier: GPL-3.0-only
#include "startup_label.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

namespace neweden {

void StartupLabel::_bind_methods()
{
}

void StartupLabel::_ready()
{
    const godot::Dictionary engine = godot::Engine::get_singleton()->get_version_info();
    const godot::String text = godot::vformat("NewEdenClient %s on %s, Godot %s", NEWEDEN_VERSION,
                                              godot::OS::get_singleton()->get_name(),
                                              engine["string"]);

    set_text(text);
    godot::UtilityFunctions::print(text);
}

} // namespace neweden

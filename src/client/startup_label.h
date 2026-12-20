// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <godot_cpp/classes/label.hpp>

namespace neweden {

// Shows the client and Godot versions, which proves that the C++ library loaded.
class StartupLabel : public godot::Label
{
    GDCLASS(StartupLabel, godot::Label)

public:
    void _ready() override;

protected:
    static void _bind_methods();
};

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <godot_cpp/classes/input_event.hpp>
#include <godot_cpp/classes/label.hpp>

namespace neweden {

// Shows how many frames a second are drawn, and how long each takes. F3 hides and shows it.
class FrameRateLabel : public godot::Label
{
    GDCLASS(FrameRateLabel, godot::Label)

public:
    void _process(double seconds) override;
    void _unhandled_input(const godot::Ref<godot::InputEvent> &event) override;

protected:
    static void _bind_methods() {}

private:
    double m_sinceShown = 1; // shows a number in the first frame
};

} // namespace neweden

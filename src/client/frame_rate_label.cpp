// SPDX-License-Identifier: GPL-3.0-only
#include "frame_rate_label.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/viewport.hpp>

namespace neweden {

namespace {

constexpr double ShownFor = 0.5; // seconds, so that the number can be read

} // namespace

void FrameRateLabel::_process(double seconds)
{
    m_sinceShown += seconds;
    if (m_sinceShown < ShownFor || !is_visible())
        return;
    m_sinceShown = 0;
    const double rate = godot::Engine::get_singleton()->get_frames_per_second();
    set_text(rate > 0 ? godot::vformat("%d fps, %.2f ms", int(rate), 1000.0 / rate)
                      : godot::String("- fps"));
}

void FrameRateLabel::_unhandled_input(const godot::Ref<godot::InputEvent> &event)
{
    const godot::Ref<godot::InputEventKey> key = event;
    if (key.is_valid() && key->is_pressed() && !key->is_echo()
        && key->get_physical_keycode() == godot::KEY_F3) {
        set_visible(!is_visible());
        m_sinceShown = ShownFor;
        get_viewport()->set_input_as_handled();
    }
}

} // namespace neweden

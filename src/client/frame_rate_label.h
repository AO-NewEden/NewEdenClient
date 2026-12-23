// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <godot_cpp/classes/input_event.hpp>
#include <godot_cpp/classes/label.hpp>

namespace neweden {

// Shows how many frames a second are drawn, how long each takes, and how long the GPU takes to
// draw the view; it also prints that every few seconds. F3 hides and shows it.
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
    double m_sinceLogged = 0;
    bool m_measuring = false;
    double m_gpuTotal = 0; // milliseconds, since it was last shown
    int m_gpuFrames = 0;
    double m_logTotal = 0; // milliseconds, since it was last printed
    int m_logFrames = 0;
};

} // namespace neweden

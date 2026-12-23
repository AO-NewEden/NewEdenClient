// SPDX-License-Identifier: GPL-3.0-only
#include "frame_rate_label.h"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

namespace neweden {

namespace {

constexpr double ShownFor = 0.5; // seconds, so that the number can be read
constexpr double LoggedEvery = 5; // seconds, for comparing runs from the log

} // namespace

void FrameRateLabel::_process(double seconds)
{
    if (!is_visible())
        return;
    auto *server = godot::RenderingServer::get_singleton();
    const godot::RID viewport = get_viewport()->get_viewport_rid();
    if (!m_measuring) {
        // The GPU's own time for each frame of the view, which doesn't change with its clock
        // the way how busy it is does.
        server->viewport_set_measure_render_time(viewport, true);
        m_measuring = true;
    }
    const double gpu = server->viewport_get_measured_render_time_gpu(viewport);
    m_gpuTotal += gpu;
    ++m_gpuFrames;
    m_logTotal += gpu;
    ++m_logFrames;
    m_sinceShown += seconds;
    m_sinceLogged += seconds;
    if (m_sinceLogged >= LoggedEvery && m_logFrames > 0) {
        godot::UtilityFunctions::print(
                godot::vformat("GPU %.3f ms a frame", m_logTotal / double(m_logFrames)));
        m_sinceLogged = 0;
        m_logTotal = 0;
        m_logFrames = 0;
    }
    if (m_sinceShown < ShownFor)
        return;
    m_sinceShown = 0;
    const double rate = godot::Engine::get_singleton()->get_frames_per_second();
    const double average = m_gpuFrames > 0 ? m_gpuTotal / double(m_gpuFrames) : 0;
    m_gpuTotal = 0;
    m_gpuFrames = 0;
    set_text(rate > 0 ? godot::vformat("%d fps, %.2f ms, GPU %.2f ms", int(rate), 1000.0 / rate,
                                       average)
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

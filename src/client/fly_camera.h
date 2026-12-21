// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/input_event.hpp>

namespace neweden {

// A camera for looking around test scenes: W, A, S and D move, E and Q go up and down, Shift goes
// faster, and the mouse looks around while its right button is held. P prints where it is, as an
// option to start PlayfieldTest there.
class FlyCamera : public godot::Camera3D
{
    GDCLASS(FlyCamera, godot::Camera3D)

public:
    void _process(double seconds) override;
    void _unhandled_input(const godot::Ref<godot::InputEvent> &event) override;

protected:
    static void _bind_methods();

private:
    void printView() const;
};

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#include "fly_camera.h"

#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>

namespace neweden {

namespace {

constexpr float Speed = 40; // metres per second
constexpr float FastSpeed = 300;
constexpr float TurnPerPixel = 0.003f; // radians
constexpr float SteepestLook = 1.55f; // just short of straight up or down

} // namespace

void FlyCamera::_bind_methods()
{
}

void FlyCamera::_process(double seconds)
{
    const auto *input = godot::Input::get_singleton();
    const auto axis = [&](godot::Key forwards, godot::Key backwards) {
        return float(input->is_physical_key_pressed(forwards))
                - float(input->is_physical_key_pressed(backwards));
    };

    const godot::Vector3 sideways(axis(godot::KEY_D, godot::KEY_A), 0,
                                  axis(godot::KEY_S, godot::KEY_W));
    const godot::Vector3 direction = get_basis().xform(sideways)
            + godot::Vector3(0, axis(godot::KEY_E, godot::KEY_Q), 0);
    const float speed = input->is_physical_key_pressed(godot::KEY_SHIFT) ? FastSpeed : Speed;
    set_position(get_position() + direction.limit_length() * speed * float(seconds));
}

void FlyCamera::_unhandled_input(const godot::Ref<godot::InputEvent> &event)
{
    auto *input = godot::Input::get_singleton();
    const godot::Ref<godot::InputEventMouseButton> button = event;
    if (button.is_valid() && button->get_button_index() == godot::MOUSE_BUTTON_RIGHT) {
        input->set_mouse_mode(button->is_pressed() ? godot::Input::MOUSE_MODE_CAPTURED
                                                   : godot::Input::MOUSE_MODE_VISIBLE);
        return;
    }

    const godot::Ref<godot::InputEventKey> key = event;
    if (key.is_valid() && key->is_pressed() && !key->is_echo()
        && key->get_physical_keycode() == godot::KEY_P) {
        printView();
        return;
    }

    const godot::Ref<godot::InputEventMouseMotion> motion = event;
    if (motion.is_valid() && input->get_mouse_mode() == godot::Input::MOUSE_MODE_CAPTURED) {
        const godot::Vector2 moved = motion->get_relative() * TurnPerPixel;
        godot::Vector3 rotation = get_rotation();
        rotation.x = std::clamp(float(rotation.x - moved.y), -SteepestLook, SteepestLook);
        rotation.y -= moved.x;
        set_rotation(rotation);
    }
}

// In the game's coordinates, as PlayfieldTest's --view takes them.
void FlyCamera::printView() const
{
    const godot::Vector3 place = get_position();
    const godot::Vector3 turned = get_rotation_degrees();
    const double turn = godot::Math::fposmod(-double(turned.y), 360.0);
    godot::UtilityFunctions::print(godot::vformat("--view=%.1f,%.1f,%.1f,%.0f,%.0f", place.x,
                                                  place.y, -place.z, turn, turned.x));
}

} // namespace neweden

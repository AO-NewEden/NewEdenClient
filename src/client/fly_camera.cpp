// SPDX-License-Identifier: GPL-3.0-only
#include "fly_camera.h"

#include "png_text.h"
#include "rubi_ka_sky.h"

#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/viewport_texture.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cstring>
#include <span>
#include <string>
#include <vector>

namespace neweden {

namespace {

constexpr float Speed = 40; // metres per second
constexpr float FastSpeed = 300;
constexpr float TurnPerPixel = 0.003f; // radians
constexpr float SteepestLook = 1.55f; // just short of straight up or down

std::string ascii(const godot::String &text)
{
    return text.ascii().get_data();
}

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
        && key->get_physical_keycode() == godot::KEY_F12) {
        saveScreenshot();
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

void FlyCamera::saveScreenshot() const
{
    // In the game's coordinates, as PlayfieldTest's --view takes them.
    const godot::Vector3 place = get_position();
    const godot::Vector3 turned = get_rotation_degrees();
    const double turn = godot::Math::fposmod(-double(turned.y), 360.0);
    const std::vector<PngText> texts{
            {"Software", "NewEdenClient " NEWEDEN_VERSION},
            {"Playfield", ascii(godot::String::num_int64(m_playfield))},
            {"Coordinates", ascii(godot::vformat("%.1f, %.1f", place.x, -place.z))},
            {"Elevation", ascii(godot::vformat("%.1f", place.y))},
            {"Direction", ascii(godot::vformat("%.1f degrees clockwise from north, "
                                               "%.1f degrees above the horizon",
                                               turn, turned.x))},
            {"View", ascii(godot::vformat("--playfield=%d --view=%.1f,%.1f,%.1f,%.1f,%.1f%s",
                                          m_playfield, place.x, place.y, -place.z, turn, turned.x,
                                          m_sky ? " --time=" + m_sky->timeText()
                                                : godot::String()))}};

    const godot::PackedByteArray picture =
            get_viewport()->get_texture()->get_image()->save_png_to_buffer();
    const std::vector<std::byte> file = addPngTexts(
            std::as_bytes(std::span(picture.ptr(), std::size_t(picture.size()))), texts);

    const godot::String folder = godot::OS::get_singleton()
                                         ->get_system_dir(godot::OS::SYSTEM_DIR_PICTURES)
                                         .path_join("NewEdenClient");
    godot::DirAccess::make_dir_recursive_absolute(folder);
    const godot::String time = godot::Time::get_singleton()
                                       ->get_datetime_string_from_system()
                                       .replace(":", "-"); // Windows doesn't allow colons
    godot::String path = folder.path_join(time + godot::String(".png"));
    for (int i = 2; godot::FileAccess::file_exists(path); ++i)
        path = folder.path_join(godot::vformat("%s %d.png", time, i));

    godot::PackedByteArray bytes;
    bytes.resize(std::int64_t(file.size()));
    std::memcpy(bytes.ptrw(), file.data(), file.size());
    const auto target = godot::FileAccess::open(path, godot::FileAccess::WRITE);
    if (file.empty() || target.is_null() || !target->store_buffer(bytes)) {
        godot::UtilityFunctions::push_error("Can't save the screenshot " + path);
        return;
    }
    godot::UtilityFunctions::print("Saved the screenshot " + path);
}

} // namespace neweden

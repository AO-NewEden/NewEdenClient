// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/input_event.hpp>

#include <cstdint>

namespace neweden {

class RubiKaSky;

// A camera for looking around test scenes: W, A, S and D move, E and Q go up and down, Shift goes
// faster, and the mouse looks around while its right button is held.
//
// F12 saves a screenshot in the folder NewEdenClient of the player's pictures. The file also holds
// the playfield, coordinates, elevation and direction, and the options to start PlayfieldTest there
// at the same time of day.
class FlyCamera : public godot::Camera3D
{
    GDCLASS(FlyCamera, godot::Camera3D)

public:
    void _process(double seconds) override;
    void _unhandled_input(const godot::Ref<godot::InputEvent> &event) override;

    // The playfield it looks at, and the sky, which knows the time, for its screenshots. The sky has
    // to stay as long as the camera.
    void setPlayfield(std::int64_t id, const RubiKaSky *sky)
    {
        m_playfield = id;
        m_sky = sky;
    }

protected:
    static void _bind_methods();

private:
    void saveScreenshot() const;

    std::int64_t m_playfield = 0;
    const RubiKaSky *m_sky = nullptr;
};

} // namespace neweden

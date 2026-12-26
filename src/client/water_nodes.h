// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <godot_cpp/classes/path3d.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

#include <optional>
#include <utility>
#include <vector>

namespace neweden {

// The water that a person places in a playfield's scene. These nodes only say where water is and how
// it runs, and what one says holds for it alone. water_editor.h shows them in the editor.
//
// Kinds of water are numbered as StillLiquid has them.

// Water at one level, which is the node's height. The curve goes round it: water lies inside
// wherever the ground is lower than the level, so the ground makes the shore, and the curve can be
// drawn roughly on the land around it.
class Lake : public godot::Path3D
{
    GDCLASS(Lake, godot::Path3D)

public:
    void setKind(int kind);
    int kind() const { return m_kind; }
    void setStandsStill(bool standsStill);
    bool standsStill() const { return m_standsStill; }

    // Whether a place in the world is inside the outline, at any height.
    bool contains(godot::Vector3 place) const;
    float level() const;

    // Three corners for each triangle of its surface, in its own coordinates.
    godot::PackedVector3Array triangles() const;

    godot::PackedStringArray _get_configuration_warnings() const override;

protected:
    static void _bind_methods();
    void _notification(int what);

private:
    void changeCurve();
    const godot::PackedVector2Array &outline() const; // x and z, in its own coordinates

    int m_kind = 0;
    bool m_standsStill = false;
    bool m_isChanging = false;
    mutable godot::PackedVector2Array m_outline;
};

// Water that runs along a path, whose height is the water's level. It has a width at each of the
// path's points.
class River : public godot::Path3D
{
    GDCLASS(River, godot::Path3D)

public:
    static constexpr float DefaultWidth = 10; // metres

    // A line across the river, in its own coordinates.
    struct Section
    {
        godot::Vector3 middle;
        godot::Vector3 side; // to the left, one metre long
        float width = 0;
    };

    // Metres from bank to bank, one for each point.
    void setWidths(const godot::PackedFloat32Array &widths);
    godot::PackedFloat32Array widths() const { return m_widths; }
    void setKind(int kind);
    int kind() const { return m_kind; }
    // Cubic metres a second.
    void setFlow(float flow);
    float flow() const { return m_flow; }
    // Whether its end leaves the playfield or runs into the sea, neither of which is a node.
    void setRunsOut(bool runsOut);
    bool runsOut() const { return m_runsOut; }

    // From its start to its end; empty if it has less than two points.
    const std::vector<Section> &sections() const;
    Section sectionAt(int point) const; // of the path

    // The nearest place in the middle of the river, and how far from the given one it is across the
    // map beyond the bank. Both are in the world.
    std::optional<std::pair<godot::Vector3, float>> nearest(godot::Vector3 place) const;

    godot::PackedVector3Array triangles() const;

    godot::PackedStringArray _get_configuration_warnings() const override;

protected:
    static void _bind_methods();
    void _notification(int what);

private:
    void changeCurve();
    bool matchWidths(); // to the path's points; returns whether they changed
    void snapEnd(int point);

    int m_kind = 0;
    float m_flow = 10;
    bool m_runsOut = false;
    bool m_isChanging = false;
    godot::PackedFloat32Array m_widths;
    std::vector<godot::Vector3> m_points; // as they were when the widths last matched
    // Points that were taken away, with their widths, for when that is undone.
    std::vector<std::pair<godot::Vector3, float>> m_removed;
    mutable std::vector<Section> m_sections;
};

// Water that falls over an edge. The node is in the middle of the lip, at the water's level. Its x
// axis runs along the lip, and the water falls towards its -z, which is the way a node looks.
class Waterfall : public godot::Node3D
{
    GDCLASS(Waterfall, godot::Node3D)

public:
    void setWidth(float width);
    float width() const { return m_width; }
    void setDrop(float drop);
    float drop() const { return m_drop; }
    void setReach(float reach);
    float reach() const { return m_reach; }
    void setKind(int kind);
    int kind() const { return m_kind; }
    // How much of the water above goes over it, in cubic metres a second.
    void setFlow(float flow);
    float flow() const { return m_flow; }

    // In the world.
    godot::Vector3 lip() const;
    godot::Vector3 foot() const;

    godot::PackedVector3Array triangles() const;

    godot::PackedStringArray _get_configuration_warnings() const override;

protected:
    static void _bind_methods();
    void _notification(int what);

private:
    void change();

    float m_width = 10; // metres along the lip
    float m_drop = 10; // metres down to where it lands
    float m_reach = 3; // metres out to there
    int m_kind = 0;
    float m_flow = 10;
};

} // namespace neweden

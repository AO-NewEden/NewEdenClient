// SPDX-License-Identifier: GPL-3.0-only
#include "water_nodes.h"

#include "playfield_water.h"

#include <godot_cpp/classes/curve3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/geometry2d.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/triangle_mesh.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace neweden {

namespace {

const char *const Waters = "neweden_water"; // the group of all these nodes

// Two waters are joined if one ends this near to the other.
constexpr float Near = 2; // metres across the map
constexpr float NearLevel = 1; // metres up or down
constexpr float SnapLevel = 5; // the same while a river's end is moved, which seldom hits the level

constexpr int Pieces = 8; // that each stretch between two points of a path is drawn in

bool isEdited()
{
    return godot::Engine::get_singleton()->is_editor_hint();
}

// Whether one of them is right depends on the others too.
void checkAll(const godot::Node3D *water)
{
    if (isEdited() && water->is_inside_tree())
        water->get_tree()->call_group(Waters, "update_configuration_warnings");
}

float across(godot::Vector3 a, godot::Vector3 b)
{
    return godot::Vector2(a.x - b.x, a.z - b.z).length();
}

void bindKind(const godot::StringName &className)
{
    const godot::String kinds = godot::vformat(
            "Water:%d,Swamp:%d,Toxic:%d,Brown:%d,Blue-green:%d", StillLiquid::Plain,
            StillLiquid::Swamp, StillLiquid::Toxic, StillLiquid::Brown, StillLiquid::BlueGreen);
    godot::ClassDB::add_property(
            className, godot::PropertyInfo(godot::Variant::INT, "kind", godot::PROPERTY_HINT_ENUM, kinds),
            "set_kind", "get_kind");
}

void bindFlow(const godot::StringName &className)
{
    const godot::PropertyInfo flow(godot::Variant::FLOAT, "flow", godot::PROPERTY_HINT_RANGE,
                                   godot::String::utf8("0,500,0.1,or_greater,suffix:m\u00b3/s"));
    godot::ClassDB::add_property(className, flow, "set_flow", "get_flow");
}

// What another water offers to one that ends at a place: the place to join it at. Nothing if none is
// near. Aside is how far beside it that may be, and upDown how far above or below.
std::optional<godot::Vector3> joinAt(const godot::Node3D *self, godot::Vector3 place, float aside,
                                     float upDown)
{
    if (!self->is_inside_tree())
        return std::nullopt;
    std::optional<godot::Vector3> joined;
    float nearest = std::numeric_limits<float>::max();
    const auto offer = [&](godot::Vector3 there, float distance) {
        if (distance < nearest && distance <= aside && std::abs(there.y - place.y) <= upDown) {
            nearest = distance;
            joined = there;
        }
    };
    const godot::TypedArray<godot::Node> all = self->get_tree()->get_nodes_in_group(Waters);
    for (int i = 0; i < all.size(); ++i) {
        godot::Object *other = all[i];
        if (other == self)
            continue;
        if (const auto *fall = godot::Object::cast_to<Waterfall>(other)) {
            // To anywhere on the lip, or to the foot.
            for (const godot::Vector3 end : {fall->lip(), fall->foot()})
                offer(end, std::max(across(end, place) - fall->width() / 2, 0.0f));
        } else if (const auto *river = godot::Object::cast_to<River>(other)) {
            if (const auto there = river->nearest(place))
                offer(there->first, there->second);
        }
    }
    if (joined)
        return joined;
    for (int i = 0; i < all.size(); ++i) {
        const auto *lake = godot::Object::cast_to<Lake>(all[i]);
        if (lake && lake != self && lake->contains(place))
            offer({place.x, lake->level(), place.z}, 0);
    }
    return joined;
}

// The imported ground of the scene that a node is in.
class GroundBelow
{
public:
    explicit GroundBelow(const godot::Node *node)
    {
        const godot::Node *scene = node->get_owner();
        const godot::Node *ground = scene ? scene->get_node_or_null("Scenery/Ground") : nullptr;
        for (int i = 0; ground && i < ground->get_child_count(); ++i) {
            const auto *piece = godot::Object::cast_to<godot::MeshInstance3D>(ground->get_child(i));
            if (piece && piece->get_mesh().is_valid())
                m_pieces.push_back({piece->get_global_transform().xform(piece->get_aabb()),
                                    piece->get_global_transform().affine_inverse(),
                                    piece->get_mesh()});
        }
    }

    // Its height at a place; nothing if there is none.
    std::optional<float> at(godot::Vector3 place) const
    {
        for (const Piece &piece : m_pieces) {
            const godot::Vector3 low = piece.box.position, high = piece.box.get_end();
            if (place.x < low.x || place.x > high.x || place.z < low.z || place.z > high.z)
                continue;
            // Godot keeps a mesh's triangles once it has made them.
            const godot::Ref<godot::TriangleMesh> triangles = piece.mesh->generate_triangle_mesh();
            if (triangles.is_null())
                continue;
            const godot::Vector3 from(place.x, high.y + 1, place.z), to(place.x, low.y - 1, place.z);
            const godot::Dictionary hit = triangles->intersect_segment(piece.toLocal.xform(from),
                                                                       piece.toLocal.xform(to));
            if (hit.has("position"))
                return piece.toLocal.affine_inverse().xform(godot::Vector3(hit["position"])).y;
        }
        return std::nullopt;
    }

private:
    struct Piece
    {
        godot::AABB box; // in the world
        godot::Transform3D toLocal;
        godot::Ref<godot::Mesh> mesh;
    };
    std::vector<Piece> m_pieces;
};

void addStrip(godot::PackedVector3Array &triangles, godot::Vector3 a, godot::Vector3 b,
              godot::Vector3 c, godot::Vector3 d) // a and b on one line across, c and d on the next
{
    for (const godot::Vector3 corner : {a, b, c, c, b, d})
        triangles.push_back(corner);
}

} // namespace

// ---- Lake ----

void Lake::_bind_methods()
{
    using godot::ClassDB, godot::D_METHOD, godot::PropertyInfo, godot::Variant;
    // So that a script can check a scene too.
    ClassDB::bind_method(D_METHOD("get_warnings"), &Lake::_get_configuration_warnings);
    ClassDB::bind_method(D_METHOD("set_kind", "kind"), &Lake::setKind);
    ClassDB::bind_method(D_METHOD("get_kind"), &Lake::kind);
    ClassDB::bind_method(D_METHOD("set_stands_still", "stands_still"), &Lake::setStandsStill);
    ClassDB::bind_method(D_METHOD("get_stands_still"), &Lake::standsStill);
    bindKind(get_class_static());
    ADD_PROPERTY(PropertyInfo(Variant::BOOL, "stands_still"), "set_stands_still",
                 "get_stands_still");
}

void Lake::_notification(int what)
{
    if (what == NOTIFICATION_ENTER_TREE) {
        const godot::Callable changed = callable_mp(this, &Lake::changeCurve);
        if (!is_connected("curve_changed", changed))
            connect("curve_changed", changed);
        add_to_group(Waters);
        set_notify_transform(isEdited());
        m_outline.clear();
    } else if (what == NOTIFICATION_TRANSFORM_CHANGED) {
        checkAll(this);
    }
}

void Lake::setKind(int kind)
{
    m_kind = kind;
    update_gizmos();
}

void Lake::setStandsStill(bool standsStill)
{
    m_standsStill = standsStill;
}

// Keeps the outline closed and level, whatever is done to its points.
void Lake::changeCurve()
{
    if (m_isChanging)
        return;
    m_isChanging = true;
    const godot::Ref<godot::Curve3D> curve = get_curve();
    if (isEdited() && curve.is_valid()) {
        if (!curve->is_closed())
            curve->set_closed(true);
        const auto level = [](godot::Vector3 place) { return godot::Vector3(place.x, 0, place.z); };
        for (int i = 0; i < curve->get_point_count(); ++i) {
            if (curve->get_point_position(i).y != 0)
                curve->set_point_position(i, level(curve->get_point_position(i)));
            if (curve->get_point_in(i).y != 0)
                curve->set_point_in(i, level(curve->get_point_in(i)));
            if (curve->get_point_out(i).y != 0)
                curve->set_point_out(i, level(curve->get_point_out(i)));
        }
    }
    m_isChanging = false;
    m_outline.clear();
    update_gizmos();
    checkAll(this);
}

const godot::PackedVector2Array &Lake::outline() const
{
    const godot::Ref<godot::Curve3D> curve = get_curve();
    if (m_outline.is_empty() && curve.is_valid() && curve->get_point_count() >= 3) {
        const int count = curve->get_point_count();
        for (int i = 0; i < count; ++i) {
            // The curve's own function doesn't go round from the last point to the first.
            const int next = (i + 1) % count;
            const godot::Vector3 from = curve->get_point_position(i);
            const godot::Vector3 out = curve->get_point_out(i), in = curve->get_point_in(next);
            const godot::Vector3 to = curve->get_point_position(next);
            const int pieces = out.is_zero_approx() && in.is_zero_approx() ? 1 : Pieces;
            for (int n = 0; n < pieces; ++n) {
                const godot::Vector3 at =
                        from.bezier_interpolate(from + out, to + in, to, float(n) / float(pieces));
                m_outline.push_back({at.x, at.z});
            }
        }
    }
    return m_outline;
}

bool Lake::contains(godot::Vector3 place) const
{
    const godot::Vector3 local = to_local(place);
    return outline().size() >= 3
           && godot::Geometry2D::get_singleton()->is_point_in_polygon({local.x, local.z}, outline());
}

float Lake::level() const
{
    return float(get_global_position().y);
}

godot::PackedVector3Array Lake::triangles() const
{
    godot::PackedVector3Array corners;
    if (outline().size() < 3)
        return corners;
    for (const int i : godot::Geometry2D::get_singleton()->triangulate_polygon(outline()))
        corners.push_back({outline()[i].x, 0, outline()[i].y});
    return corners;
}

godot::PackedStringArray Lake::_get_configuration_warnings() const
{
    godot::PackedStringArray warnings;
    if (outline().size() < 3) {
        warnings.push_back("A lake needs an outline of at least three points.");
        return warnings;
    }
    if (triangles().is_empty())
        warnings.push_back("The outline crosses itself.");
    if (!is_inside_tree())
        return warnings;
    if (get_global_basis().get_column(1).normalized().y < 0.9999f)
        warnings.push_back("Water lies level: turn the lake around its upright axis only.");
    godot::Rect2 box(outline()[0], {});
    for (const godot::Vector2 corner : outline())
        box = box.expand(corner);
    const GroundBelow ground(this);
    constexpr int Samples = 24;
    bool hasGround = false, hasWater = false;
    for (int i = 0; i < Samples * Samples && !hasWater; ++i) {
        const godot::Vector2 share((float(i % Samples) + 0.5f) / Samples,
                                   (float(i / Samples) + 0.5f) / Samples);
        const godot::Vector2 at = box.position + box.size * share;
        const godot::Vector3 place = to_global({at.x, 0, at.y});
        if (!contains(place))
            continue;
        if (const auto height = ground.at(place)) {
            hasGround = true;
            hasWater = *height < level();
        }
    }
    if (hasGround && !hasWater)
        warnings.push_back("The ground is higher than the water everywhere: move the lake up.");
    return warnings;
}

// ---- River ----

void River::_bind_methods()
{
    using godot::ClassDB, godot::D_METHOD, godot::PropertyInfo, godot::Variant;
    ClassDB::bind_method(D_METHOD("get_warnings"), &River::_get_configuration_warnings);
    ClassDB::bind_method(D_METHOD("set_widths", "widths"), &River::setWidths);
    ClassDB::bind_method(D_METHOD("get_widths"), &River::widths);
    ClassDB::bind_method(D_METHOD("set_kind", "kind"), &River::setKind);
    ClassDB::bind_method(D_METHOD("get_kind"), &River::kind);
    ClassDB::bind_method(D_METHOD("set_flow", "flow"), &River::setFlow);
    ClassDB::bind_method(D_METHOD("get_flow"), &River::flow);
    ClassDB::bind_method(D_METHOD("set_runs_out", "runs_out"), &River::setRunsOut);
    ClassDB::bind_method(D_METHOD("get_runs_out"), &River::runsOut);
    bindKind(get_class_static());
    bindFlow(get_class_static());
    ADD_PROPERTY(PropertyInfo(Variant::PACKED_FLOAT32_ARRAY, "widths"), "set_widths", "get_widths");
    ADD_PROPERTY(PropertyInfo(Variant::BOOL, "runs_out"), "set_runs_out", "get_runs_out");
}

void River::_notification(int what)
{
    if (what == NOTIFICATION_ENTER_TREE) {
        const godot::Callable changed = callable_mp(this, &River::changeCurve);
        if (!is_connected("curve_changed", changed))
            connect("curve_changed", changed);
        add_to_group(Waters);
        set_notify_transform(isEdited());
        matchWidths();
        m_sections.clear();
    } else if (what == NOTIFICATION_TRANSFORM_CHANGED) {
        checkAll(this);
    }
}

void River::setWidths(const godot::PackedFloat32Array &widths)
{
    m_widths = widths;
    if (is_inside_tree())
        matchWidths();
    m_sections.clear();
    update_gizmos();
    checkAll(this);
}

void River::setKind(int kind)
{
    m_kind = kind;
    update_gizmos();
}

void River::setFlow(float flow)
{
    m_flow = std::max(flow, 0.0f);
}

void River::setRunsOut(bool runsOut)
{
    m_runsOut = runsOut;
    checkAll(this);
}

void River::changeCurve()
{
    if (m_isChanging)
        return;
    m_isChanging = true;
    const godot::Ref<godot::Curve3D> curve = get_curve();
    if (isEdited() && curve.is_valid() && curve->get_point_count() >= 2) {
        // Only an end that was just moved: the others stay where somebody put them.
        const int last = curve->get_point_count() - 1;
        if (m_points.empty() || !curve->get_point_position(0).is_equal_approx(m_points.front()))
            snapEnd(0);
        if (m_points.empty() || !curve->get_point_position(last).is_equal_approx(m_points.back()))
            snapEnd(last);
    }
    m_isChanging = false;
    if (matchWidths())
        notify_property_list_changed();
    m_sections.clear();
    update_gizmos();
    checkAll(this);
}

void River::snapEnd(int point)
{
    const godot::Ref<godot::Curve3D> curve = get_curve();
    const godot::Vector3 place = to_global(curve->get_point_position(point));
    if (const auto there = joinAt(this, place, Near, SnapLevel))
        curve->set_point_position(point, to_local(*there));
}

// A point that's added in the path gets the width that the river has there.
bool River::matchWidths()
{
    const godot::Ref<godot::Curve3D> curve = get_curve();
    std::vector<godot::Vector3> points;
    for (int i = 0; curve.is_valid() && i < curve->get_point_count(); ++i)
        points.push_back(curve->get_point_position(i));
    const std::size_t count = points.size(), before = m_points.size();
    const bool isChanged = std::size_t(m_widths.size()) != count;
    if (isChanged) {
        std::size_t same = 0; // points at the start that are as they were
        while (same < std::min(count, before) && points[same].is_equal_approx(m_points[same]))
            ++same;
        const bool wasRight = std::size_t(m_widths.size()) == before;
        if (wasRight && count == before + 1) {
            const float in = same > 0 ? m_widths[int(same) - 1] : 0;
            const float out = same < before ? m_widths[int(same)] : in;
            float width = before == 0 ? DefaultWidth : ((same > 0 ? in : out) + out) / 2;
            for (const auto &[place, had] : m_removed) {
                if (place.is_equal_approx(points[same]))
                    width = had;
            }
            m_widths.insert(int(same), width);
        } else if (wasRight && count + 1 == before) {
            m_removed.emplace_back(m_points[same], m_widths[int(same)]);
            m_widths.remove_at(int(same));
        } else {
            const int had = int(m_widths.size());
            const float width = had > 0 ? m_widths[had - 1] : DefaultWidth;
            m_widths.resize(int(count));
            for (int i = had; i < int(count); ++i)
                m_widths.set(i, width);
        }
    }
    m_points = std::move(points);
    return isChanged;
}

const std::vector<River::Section> &River::sections() const
{
    const godot::Ref<godot::Curve3D> curve = get_curve();
    const int count = curve.is_valid() ? curve->get_point_count() : 0;
    if (!m_sections.empty() || count < 2)
        return m_sections;
    for (int i = 0; i + 1 < count; ++i) {
        const auto widthAt = [this](int point) {
            return point < m_widths.size() ? m_widths[point] : DefaultWidth;
        };
        for (int n = i == 0 ? 0 : 1; n <= Pieces; ++n) {
            const float share = float(n) / Pieces;
            Section section;
            section.middle = curve->sample(i, share);
            section.width = std::lerp(widthAt(i), widthAt(i + 1), share);
            m_sections.push_back(section);
        }
    }
    godot::Vector3 side(1, 0, 0);
    for (std::size_t i = 0; i < m_sections.size(); ++i) {
        const godot::Vector3 way = m_sections[std::min(i + 1, m_sections.size() - 1)].middle
                                   - m_sections[i > 0 ? i - 1 : 0].middle;
        const godot::Vector3 left(way.z, 0, -way.x);
        if (!left.is_zero_approx())
            side = left.normalized();
        m_sections[i].side = side;
    }
    return m_sections;
}

River::Section River::sectionAt(int point) const
{
    const std::size_t i = std::size_t(point) * Pieces;
    return i < sections().size() ? sections()[i] : Section();
}

std::optional<std::pair<godot::Vector3, float>> River::nearest(godot::Vector3 place) const
{
    std::optional<std::pair<godot::Vector3, float>> found;
    const godot::Vector3 local = to_local(place);
    for (std::size_t i = 0; i + 1 < sections().size(); ++i) {
        const Section &a = sections()[i], &b = sections()[i + 1];
        const godot::Vector2 from(a.middle.x, a.middle.z);
        const godot::Vector2 way(b.middle.x - a.middle.x, b.middle.z - a.middle.z);
        const float square = float(way.length_squared());
        const float share =
                square > 0 ? float(std::clamp((godot::Vector2(local.x, local.z) - from).dot(way)
                                                      / square,
                                              godot::real_t(0), godot::real_t(1)))
                           : 0;
        const godot::Vector3 there = a.middle.lerp(b.middle, share);
        const float beyond =
                std::max(across(there, local) - std::lerp(a.width, b.width, share) / 2, 0.0f);
        // In the river itself, the nearest place of its middle counts.
        if (!found || beyond < found->second
            || (beyond == found->second && across(there, local) < across(found->first, local)))
            found = {there, beyond};
    }
    if (found)
        found->first = to_global(found->first);
    return found;
}

godot::PackedVector3Array River::triangles() const
{
    godot::PackedVector3Array corners;
    for (std::size_t i = 0; i + 1 < sections().size(); ++i) {
        const Section &a = sections()[i], &b = sections()[i + 1];
        addStrip(corners, a.middle + a.side * a.width / 2, a.middle - a.side * a.width / 2,
                 b.middle + b.side * b.width / 2, b.middle - b.side * b.width / 2);
    }
    return corners;
}

godot::PackedStringArray River::_get_configuration_warnings() const
{
    godot::PackedStringArray warnings;
    if (sections().empty()) {
        warnings.push_back("A river needs a path of at least two points.");
        return warnings;
    }
    if (!is_inside_tree())
        return warnings;
    constexpr float MayRise = 0.05f; // metres
    const auto place = [this](const Section &section) { return to_global(section.middle); };
    if (!m_runsOut && !joinAt(this, place(sections().back()), Near, NearLevel))
        warnings.push_back("The river ends nowhere. Move its end to a lake, another river or a "
                           "waterfall, or turn on \"Runs Out\" if it leaves the playfield or runs "
                           "into the sea.");
    float lowest = float(place(sections().front()).y);
    const GroundBelow ground(this);
    std::optional<int> up, under; // the first point of the path that it's after
    for (std::size_t i = 0; i < sections().size(); ++i) {
        const godot::Vector3 here = place(sections()[i]);
        if (!up && here.y > lowest + MayRise)
            up = int(i) / Pieces;
        lowest = std::min(lowest, float(here.y));
        const auto height = under ? std::nullopt : ground.at(here);
        if (height && *height > here.y + MayRise)
            under = int(i) / Pieces;
    }
    if (up)
        warnings.push_back(godot::vformat("The river runs uphill after point %d.", *up));
    if (under)
        warnings.push_back(godot::vformat("The river is under the ground after point %d.", *under));
    return warnings;
}

// ---- Waterfall ----

void Waterfall::_bind_methods()
{
    using godot::ClassDB, godot::D_METHOD, godot::PropertyInfo, godot::Variant;
    ClassDB::bind_method(D_METHOD("get_warnings"), &Waterfall::_get_configuration_warnings);
    ClassDB::bind_method(D_METHOD("set_width", "width"), &Waterfall::setWidth);
    ClassDB::bind_method(D_METHOD("get_width"), &Waterfall::width);
    ClassDB::bind_method(D_METHOD("set_drop", "drop"), &Waterfall::setDrop);
    ClassDB::bind_method(D_METHOD("get_drop"), &Waterfall::drop);
    ClassDB::bind_method(D_METHOD("set_reach", "reach"), &Waterfall::setReach);
    ClassDB::bind_method(D_METHOD("get_reach"), &Waterfall::reach);
    ClassDB::bind_method(D_METHOD("set_kind", "kind"), &Waterfall::setKind);
    ClassDB::bind_method(D_METHOD("get_kind"), &Waterfall::kind);
    ClassDB::bind_method(D_METHOD("set_flow", "flow"), &Waterfall::setFlow);
    ClassDB::bind_method(D_METHOD("get_flow"), &Waterfall::flow);
    const char *const metres = "0.1,100,0.1,or_greater,suffix:m";
    bindKind(get_class_static());
    bindFlow(get_class_static());
    ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "width", godot::PROPERTY_HINT_RANGE, metres),
                 "set_width", "get_width");
    ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "drop", godot::PROPERTY_HINT_RANGE, metres),
                 "set_drop", "get_drop");
    ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "reach", godot::PROPERTY_HINT_RANGE,
                              "0,100,0.1,or_greater,suffix:m"),
                 "set_reach", "get_reach");
}

void Waterfall::_notification(int what)
{
    if (what == NOTIFICATION_ENTER_TREE) {
        add_to_group(Waters);
        set_notify_transform(isEdited());
    } else if (what == NOTIFICATION_TRANSFORM_CHANGED) {
        checkAll(this);
    }
}

void Waterfall::change()
{
    update_gizmos();
    checkAll(this);
}

void Waterfall::setWidth(float width)
{
    m_width = std::max(width, 0.1f);
    change();
}

void Waterfall::setDrop(float drop)
{
    m_drop = std::max(drop, 0.1f);
    change();
}

void Waterfall::setReach(float reach)
{
    m_reach = std::max(reach, 0.0f);
    change();
}

void Waterfall::setKind(int kind)
{
    m_kind = kind;
    update_gizmos();
}

void Waterfall::setFlow(float flow)
{
    m_flow = std::max(flow, 0.0f);
}

godot::Vector3 Waterfall::lip() const
{
    return get_global_position();
}

godot::Vector3 Waterfall::foot() const
{
    return to_global({0, -m_drop, -m_reach});
}

godot::PackedVector3Array Waterfall::triangles() const
{
    // In the curve that falling water follows.
    godot::PackedVector3Array corners;
    const godot::Vector3 side(m_width / 2, 0, 0);
    godot::Vector3 before;
    for (int n = 1; n <= Pieces; ++n) {
        const float share = float(n) / Pieces;
        const godot::Vector3 here(0, -m_drop * share * share, -m_reach * share);
        addStrip(corners, before - side, before + side, here - side, here + side);
        before = here;
    }
    return corners;
}

godot::PackedStringArray Waterfall::_get_configuration_warnings() const
{
    godot::PackedStringArray warnings;
    if (!is_inside_tree())
        return warnings;
    // A lake's water ends at the lip, so that the lip itself can lie just outside.
    const godot::Vector3 before = to_global({0, 0, Near});
    if (!joinAt(this, lip(), Near, NearLevel) && !joinAt(this, before, Near, NearLevel))
        warnings.push_back("No water comes to the waterfall. Move it to the edge of a lake or to the "
                           "end of a river, at the level of the water.");
    if (!joinAt(this, foot(), Near, NearLevel))
        warnings.push_back("The waterfall doesn't land in a lake or a river. Move its foot down to "
                           "the water, or place some there.");
    return warnings;
}

} // namespace neweden

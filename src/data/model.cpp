// SPDX-License-Identifier: GPL-3.0-only
// The format was worked out by Modern Anarchy Online (see THIRD-PARTY-NOTICES.md).
//
// A record has a version, notes about its animation, a colour, and an object archive. The archive's
// objects form a tree of frames, each placed relative to the one above it. Some frames have meshes,
// which have a material, vertices and triangles.
#include "model.h"

#include "byte_reader.h"
#include "little_endian.h"
#include "object_archive.h"
#include "playfield_ground.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <string_view>

namespace neweden {

namespace {

using Object = ObjectArchive::Object;
using Vector = std::array<float, 3>;

constexpr std::size_t RecordHeaderSize = 12; // type, id, version
constexpr std::uint32_t KnownVersion = 3;
constexpr std::size_t NoteSize = 36; // a time and a name
constexpr int MaxDepth = 64; // of the tree

// Parts with these names only matter to the original's engine.
constexpr std::string_view OccluderStart = "[OCC]"; // hides what is behind it from being drawn
constexpr std::string_view InvisibleWord = "invis";

// What a vertex has, as Direct3D's vertex formats tell.
constexpr std::uint32_t PositionMask = 0xe;
constexpr std::uint32_t PlainPosition = 0x2;
constexpr std::uint32_t HasNormal = 0x10;
constexpr std::uint32_t HasDiffuse = 0x40;
constexpr std::uint32_t HasSpecular = 0x80;

// Direct3D's render states, as numbered in the materials.
namespace RenderState {
constexpr std::int32_t WritesDepth = 14;
constexpr std::int32_t TestsAlpha = 15;
constexpr std::int32_t TargetFactor = 20;
constexpr std::int32_t Culling = 22;
constexpr std::int32_t AlphaCutoff = 24;
constexpr std::int32_t Blends = 27;
} // namespace RenderState

// A turn, stretch and move: where the three axes and the origin go. Positions are rows, so the first
// of two transforms is on the left.
struct Transform
{
    std::array<Vector, 3> axes{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    Vector origin{};
};

Vector turnAndStretch(const Vector &v, const Transform &t)
{
    Vector result{};
    for (std::size_t i = 0; i < 3; ++i) {
        for (std::size_t axis = 0; axis < 3; ++axis)
            result[i] += v[axis] * t.axes[axis][i];
    }
    return result;
}

Vector transformed(const Vector &v, const Transform &t)
{
    Vector result = turnAndStretch(v, t);
    for (std::size_t i = 0; i < 3; ++i)
        result[i] += t.origin[i];
    return result;
}

Transform combine(const Transform &first, const Transform &second)
{
    Transform result;
    for (std::size_t axis = 0; axis < 3; ++axis)
        result.axes[axis] = turnAndStretch(first.axes[axis], second);
    result.origin = transformed(first.origin, second);
    return result;
}

Vector cross(const Vector &a, const Vector &b)
{
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

float dot(const Vector &a, const Vector &b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

// Normals stay at right angles to their surface, also when it's stretched.
Transform forNormals(const Transform &t)
{
    Transform result;
    result.axes = {cross(t.axes[1], t.axes[2]), cross(t.axes[2], t.axes[0]),
                   cross(t.axes[0], t.axes[1])};
    if (dot(t.axes[0], result.axes[0]) < 0) { // mirrored
        for (Vector &axis : result.axes)
            axis = {-axis[0], -axis[1], -axis[2]};
    }
    return result;
}

Vector normalized(const Vector &v)
{
    const float length = std::sqrt(dot(v, v));
    return length > 0 ? Vector{v[0] / length, v[1] / length, v[2] / length} : Vector{0, 1, 0};
}

Transform turnAndMove(std::span<const float> rotation, std::span<const float> position)
{
    Transform result;
    if (rotation.size() >= 4) {
        const float x = rotation[0];
        const float y = rotation[1];
        const float z = rotation[2];
        const float w = rotation[3];
        result.axes = {{{1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)},
                        {2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)},
                        {2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)}}};
    }
    if (position.size() >= 3)
        std::copy_n(position.begin(), 3, result.origin.begin());
    return result;
}

std::vector<float> readReals(std::span<const std::byte> data, std::size_t count)
{
    std::vector<float> result;
    if (data.size() < count * 4)
        return result;
    ByteReader reader(data);
    for (std::size_t i = 0; i < count; ++i)
        result.push_back(reader.real());
    return result;
}

Vector readColor(const Object &object, std::string_view name, const Vector &otherwise)
{
    const auto values = object.reals(name);
    return values.size() < 3 ? otherwise : Vector{values[0], values[1], values[2]};
}

// Builds a model from an archive. Every function returns false, and sets m_error, if it's damaged.
class ModelReader
{
public:
    explicit ModelReader(const ObjectArchive &archive)
        : m_archive(archive), m_visited(archive.objects().size())
    {
    }

    bool read()
    {
        for (const std::int32_t root : m_archive.root().integers("obj")) {
            if (!readFrame(root, {}, 0))
                return false;
        }
        return true;
    }

    Model model;
    const char *error = "";

private:
    bool fail(const char *reason)
    {
        error = reason;
        return false;
    }

    const Object *find(const Object &object, std::string_view reference) const
    {
        return m_archive.object(object.integer(reference, -1));
    }

    // The frame's first pose, which comes before its own place. Frames without an animation can have
    // a matrix instead.
    Transform readPose(const Object &frame) const
    {
        if (const Object *animation = find(frame, "anim")) {
            const auto turns = animation->data("rot_keys"); // each a quaternion and a time
            const auto moves = animation->data("trans_keys"); // each a position and a time
            return turnAndMove(turns.empty() ? std::vector<float>() : readReals(turns[0], 4),
                               moves.empty() ? std::vector<float>() : readReals(moves[0], 3));
        }
        Transform result;
        const auto matrix = frame.reals("anim_matrix");
        if (matrix.size() >= 16) {
            for (std::size_t axis = 0; axis < 3; ++axis)
                std::copy_n(matrix.begin() + std::ptrdiff_t(axis * 4), 3,
                            result.axes[axis].begin());
            std::copy_n(matrix.begin() + 12, 3, result.origin.begin());
        }
        return result;
    }

    bool readFrame(std::int32_t index, const Transform &parent, int depth)
    {
        const Object *frame = m_archive.object(index);
        if (!frame)
            return true;
        if (depth > MaxDepth || m_visited[std::size_t(index)])
            return fail("its frames don't form a tree");
        m_visited[std::size_t(index)] = true;

        // The place of the topmost frame is only where it stood in the artist's program. The original
        // replaces it with the object's place in the playfield.
        Transform place;
        if (depth > 0)
            place = turnAndMove(frame->reals("local_rot"), frame->reals("local_pos"));
        const auto scale = frame->reals("scale");
        if (!scale.empty()) {
            for (Vector &axis : place.axes) {
                for (float &value : axis)
                    value *= scale[0];
            }
        }
        const Transform toModel = combine(combine(readPose(*frame), place), parent);

        if (frame->className == "RTriMesh_t") {
            if (const Object *data = find(*frame, "data")) {
                const auto names = data->texts("name");
                const std::string name(names.empty() ? std::string_view() : names[0]);
                if (name.starts_with(OccluderStart))
                    return true; // and nothing below it
                if (!readMeshes(*data, name, toModel))
                    return false;
            }
        }
        for (const std::int32_t child : frame->integers("chld")) {
            if (!readFrame(child, toModel, depth + 1))
                return false;
        }
        return true;
    }

    bool readMeshes(const Object &data, const std::string &name, const Transform &toModel)
    {
        const bool isInvisible = name.find(InvisibleWord) != std::string::npos;
        for (const std::int32_t index : data.integers("mesh")) {
            const std::uint32_t number = m_meshCount++; // invisible ones have a number too
            const Object *mesh = m_archive.object(index);
            if (!mesh || isInvisible)
                continue;
            Model::Part part;
            part.name = name;
            part.number = number;
            if (!readVertices(*mesh, toModel, part) || !readCorners(*mesh, part))
                return false;
            part.material = readMaterial(mesh->integer("material", -1));
            if (!part.corners.empty())
                model.parts.push_back(std::move(part));
        }
        return true;
    }

    bool readVertices(const Object &mesh, const Transform &toModel, Model::Part &part)
    {
        const auto description = mesh.data("vb_desc"); // its size, 0, the format, the count
        const auto vertices = mesh.data("vertices");
        if (description.empty() || description[0].size() < 16 || vertices.empty())
            return fail("a mesh has no vertices");
        const std::uint32_t format = little32(description[0], 8);
        const std::size_t count = little32(description[0], 12);
        if ((format & PositionMask) != PlainPosition)
            return fail("a mesh has vertices of an unknown kind");

        const std::size_t colors = (format & HasDiffuse ? 4 : 0) + (format & HasSpecular ? 4 : 0);
        const std::size_t texturePlaces = format >> 8 & 0xf;
        const std::size_t size =
                12 + (format & HasNormal ? 12 : 0) + colors + texturePlaces * 8;
        if (count > vertices[0].size() / size)
            return fail("a mesh's vertices are cut off");

        const Transform normals = forNormals(toModel);
        part.vertices.resize(count);
        for (std::size_t i = 0; i < count; ++i) {
            ByteReader reader(vertices[0].subspan(i * size, size));
            Model::Vertex &vertex = part.vertices[i];
            for (float &value : vertex.position)
                value = reader.real();
            vertex.position = transformed(vertex.position, toModel);
            if (format & HasNormal) {
                for (float &value : vertex.normal)
                    value = reader.real();
                vertex.normal = normalized(turnAndStretch(vertex.normal, normals));
            }
            reader.take(colors);
            if (texturePlaces > 0)
                vertex.texturePlace = {reader.real(), reader.real()};
            for (const float value : vertex.position) {
                if (!std::isfinite(value))
                    return fail("a vertex has no place");
            }
        }
        return true;
    }

    bool readCorners(const Object &mesh, Model::Part &part)
    {
        const Object *list = find(mesh, "trilist");
        const auto triangles = list ? list->data("triangles") : std::vector<std::span<const std::byte>>();
        if (triangles.empty())
            return true;
        if (triangles[0].size() % 6 != 0)
            return fail("a triangle is cut off");
        for (std::size_t i = 0; i < triangles[0].size(); i += 2) {
            const std::uint16_t corner = little16(triangles[0], i);
            if (corner >= part.vertices.size())
                return fail("a triangle uses a vertex that doesn't exist");
            part.corners.push_back(corner);
        }
        return true;
    }

    // The place of the material in the model's list, where it's added if it's new.
    std::size_t readMaterial(std::int32_t index)
    {
        const auto [known, isNew] = m_materials.emplace(index, model.materials.size());
        if (!isNew)
            return known->second;
        Model::Material &material = model.materials.emplace_back();
        const Object *object = m_archive.object(index);
        if (!object)
            return known->second;

        const auto names = object->texts("name");
        if (!names.empty())
            material.name = names[0];
        material.diffuse = readColor(*object, "diff", material.diffuse);
        material.specular = readColor(*object, "spec", material.specular);
        material.emissive = readColor(*object, "emis", material.emissive);
        const auto opacity = object->reals("opac");
        if (!opacity.empty())
            material.opacity = opacity[0];
        if (const Object *states = find(*object, "delta_state"))
            readStates(*states, material);
        return known->second;
    }

    void readStates(const Object &states, Model::Material &material)
    {
        const auto types = states.integers("rst_type");
        const auto values = states.integers("rst_value");
        const auto state = [&](std::int32_t type, std::int32_t otherwise) {
            const auto found = std::ranges::find(types, type);
            const auto i = std::size_t(found - types.begin());
            return i < types.size() && i < values.size() ? values[i] : otherwise;
        };
        material.hidesWhatIsBehind = state(RenderState::WritesDepth, 1) != 0;
        material.twoSided = state(RenderState::Culling, 0) == 1;
        if (state(RenderState::TestsAlpha, 0) == 1)
            material.cutoff = std::uint8_t(state(RenderState::AlphaCutoff, 0));

        material.alphaIsLight = usesAlphaAsLight(states);
        if (state(RenderState::Blends, 0) == 1 && !material.alphaIsLight)
            material.blend = state(RenderState::TargetFactor, 0) == 2 ? Model::Blend::Add
                                                                      : Model::Blend::Alpha;

        for (const std::int32_t index : states.integers("tch_text")) {
            const Object *texture = m_archive.object(index);
            const Object *creator = texture ? find(*texture, "creator") : nullptr;
            if (creator && creator->integer("type") == std::int32_t(RecordType::ObjectTexture))
                material.textures.push_back(std::uint32_t(creator->integer("inst")));
        }
    }

    // The first texture stage then adds the texture's alpha to the light, and passes no alpha on.
    static bool usesAlphaAsLight(const Object &states)
    {
        constexpr std::int32_t ColorSource = 2;
        constexpr std::int32_t FromAlpha = 0x20;
        constexpr std::int32_t AlphaOperation = 4;
        constexpr std::int32_t Disabled = 1;
        const auto types = states.integers("tst_type");
        const auto values = states.integers("tst_value");
        const auto count = std::min({types.size(), values.size(),
                                     std::size_t(std::max(0, states.integer("tstm_count")))});
        bool readsAlpha = false;
        bool dropsAlpha = false;
        for (std::size_t i = 0; i < count; ++i) {
            readsAlpha |= types[i] == ColorSource && (values[i] & FromAlpha);
            dropsAlpha |= types[i] == AlphaOperation && values[i] == Disabled;
        }
        return readsAlpha && dropsAlpha;
    }

    const ObjectArchive &m_archive;
    std::vector<bool> m_visited; // of the archive's objects
    std::map<std::int32_t, std::size_t> m_materials; // places by the archive's numbers
    std::uint32_t m_meshCount = 0;
};

} // namespace

std::optional<Model> readModel(std::span<const std::byte> record, std::string &error)
{
    ByteReader reader(record);
    reader.take(RecordHeaderSize);
    if (reader.number(4) != KnownVersion) {
        error = "the model has an unknown format";
        return std::nullopt;
    }
    const std::size_t notes = reader.number(4);
    reader.take(notes * NoteSize);
    reader.number(4); // a colour that isn't needed
    if (reader.failed()) {
        error = "the model is cut off";
        return std::nullopt;
    }

    const auto archive = ObjectArchive::read(reader.rest(), error);
    if (!archive)
        return std::nullopt;
    ModelReader model(*archive);
    if (!model.read()) {
        error = std::string("the model is damaged: ") + model.error;
        return std::nullopt;
    }
    return std::move(model.model);
}

bool showsLava(std::uint32_t texture)
{
    // Found by looking through every reddish texture of the placed models. 13617 isn't here: it
    // looks like lava, but belongs to a lava lamp.
    constexpr std::array<std::uint32_t, 10> Textures{
            119188, 119189, 206531, // only lava
            206216, 206217, // in a crack
            206846, 206849, 214997, 225772, 227093, // with rock along one side
    };
    return std::ranges::find(Textures, texture) != Textures.end();
}

} // namespace neweden

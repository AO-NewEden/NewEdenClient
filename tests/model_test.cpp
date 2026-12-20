// SPDX-License-Identifier: GPL-3.0-only
// Uses small models made here, never records from the game.
#include "model.h"
#include "object_archive.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <functional>

using namespace neweden;
using Catch::Approx;
using Type = ObjectArchive::Type;

namespace {

std::string number(std::uint32_t value)
{
    std::string result;
    for (int shift = 0; shift < 32; shift += 8)
        result += char(value >> shift);
    return result;
}

std::string integers(const std::vector<std::int32_t> &values)
{
    std::string result;
    for (const std::int32_t value : values)
        result += number(std::uint32_t(value));
    return result;
}

std::string reals(const std::vector<float> &values)
{
    std::string result;
    for (const float value : values)
        result += number(std::bit_cast<std::uint32_t>(value));
    return result;
}

std::string sized(const std::string &data)
{
    return number(std::uint32_t(data.size())) + data;
}

struct TestModel
{
    struct Field
    {
        std::string name;
        Type type;
        std::uint32_t valueSize;
        std::string values;
    };
    using Object = std::vector<Field>;

    std::vector<std::string> symbols;
    std::vector<Object> objects;
    std::vector<std::int32_t> roots;

    static Field reference(const std::string &name, const std::vector<std::int32_t> &objects)
    {
        return {name, Type::Object, 4, integers(objects)};
    }
    static Field data(const std::string &name, const std::string &value)
    {
        return {name, Type::Data, 0, sized(value)};
    }
    static Field text(const std::string &name, const std::string &value)
    {
        return {name, Type::Text, 0, sized(value)};
    }

    char symbol(const std::string &name)
    {
        auto found = std::ranges::find(symbols, name);
        if (found == symbols.end())
            found = symbols.insert(symbols.end(), name);
        return char(found - symbols.begin());
    }

    std::int32_t add(const std::string &className, Object fields)
    {
        fields.push_back({"__class_id__", Type::Int32, 4, integers({symbol(className)})});
        objects.push_back(std::move(fields));
        return std::int32_t(objects.size()) - 1;
    }

    // One triangle: 0, 0, 0, then x = 2, then y = 1. It faces -z.
    std::int32_t addTriangle(std::int32_t material = -1, std::int32_t lastCorner = 2)
    {
        std::string vertices;
        for (const auto &[x, y] : {std::pair(0.0f, 0.0f), {0.0f, 1.0f}, {2.0f, 0.0f}})
            vertices += reals({x, y, 0, 0, 0, -1}) + number(0xffffffff) + reals({x, y});
        const std::string corners{0, 0, 1, 0, char(lastCorner), 0};
        const auto list = add("TriList", {data("triangles", corners)});
        return add("SimpleMesh", {reference("trilist", {list}), reference("material", {material}),
                                  {"vb_desc", Type::Data, 16, integers({16, 0, 0x152, 3})},
                                  data("vertices", vertices)});
    }

    std::int32_t addFrame(const std::string &name, const std::vector<std::int32_t> &meshes,
                          const std::vector<std::int32_t> &children = {}, Object more = {})
    {
        more.push_back(reference("chld", children));
        if (meshes.empty())
            return add("RRefFrame_t", std::move(more));
        more.push_back(reference("data", {add("FAFTriMeshData_t", {text("name", name),
                                                                   reference("mesh", meshes)})}));
        return add("RTriMesh_t", std::move(more));
    }

    std::string object(const Object &fields)
    {
        std::string result = number(1) + number(std::uint32_t(fields.size()));
        for (const Field &field : fields)
            result += symbol(field.name) + number(std::uint32_t(field.type))
                    + number(field.valueSize) + sized(field.values);
        return sized(result);
    }

    std::string record()
    {
        std::string contents = object({reference("obj", roots)});
        for (const Object &fields : objects)
            contents += object(fields);
        std::string names = number(std::uint32_t(symbols.size()));
        for (const std::string &name : symbols)
            names += std::string("0\0", 2) + name + '\0';
        return std::string(12, 'h') + number(3) + number(1) + std::string(36, 'n') + number(0)
                + number(1) + names + number(std::uint32_t(objects.size())) + contents;
    }
};

std::optional<Model> read(const std::string &record, std::string &error)
{
    return readModel(std::as_bytes(std::span(record)), error);
}

Model readGood(TestModel &model)
{
    std::string error;
    const auto result = read(model.record(), error);
    INFO(error);
    REQUIRE(result);
    return *result;
}

void checkPlace(const std::array<float, 3> &place, const std::array<float, 3> &expected)
{
    for (std::size_t i = 0; i < 3; ++i)
        CHECK(place[i] == Approx(expected[i]).margin(0.0001));
}

const TestModel::Field TurnedAroundY{"local_rot", Type::Quaternion, 16,
                                     reals({0, 0.7071068f, 0, 0.7071068f})}; // z to x
TestModel::Field moved(float x, float y, float z)
{
    return {"local_pos", Type::Vector3, 12, reals({x, y, z})};
}
TestModel::Field scaled(float scale)
{
    return {"scale", Type::Float, 4, reals({scale})};
}

} // namespace

TEST_CASE("A model's frames place its parts")
{
    TestModel test;
    const auto leaf = test.addFrame("leaf", {test.addTriangle()}, {},
                                    {TurnedAroundY, moved(5, 0, 0)});
    // The topmost frame's own place doesn't count, but its size does.
    test.roots = {test.addFrame("body", {test.addTriangle()}, {leaf},
                                {TurnedAroundY, moved(100, 100, 100), scaled(2)})};
    const Model model = readGood(test);
    REQUIRE(model.parts.size() == 2);

    const auto &body = model.parts[0];
    CHECK(body.name == "body");
    CHECK(body.number == 0);
    REQUIRE(body.vertices.size() == 3);
    CHECK(body.corners == std::vector<std::uint16_t>{0, 1, 2});
    checkPlace(body.vertices[1].position, {0, 2, 0});
    checkPlace(body.vertices[2].position, {4, 0, 0});
    checkPlace(body.vertices[0].normal, {0, 0, -1});
    CHECK(body.vertices[2].texturePlace == std::array{2.0f, 0.0f});

    const auto &turned = model.parts[1];
    CHECK(turned.number == 1);
    checkPlace(turned.vertices[0].position, {10, 0, 0});
    checkPlace(turned.vertices[2].position, {10, 0, -4});
    checkPlace(turned.vertices[0].normal, {-1, 0, 0});
}

TEST_CASE("A frame's matrix and first pose come before its place")
{
    TestModel test;
    // Stretches y by 3 and moves by 1, 2, 3.
    const TestModel::Field matrix{"anim_matrix", Type::Matrix4, 64,
                                  reals({1, 0, 0, 0, 0, 3, 0, 0, 0, 0, 1, 0, 1, 2, 3, 1})};
    const auto keys = test.add("FAFAnim_t", {
            TestModel::data("trans_keys", reals({7, 8, 9, 0, 70, 80, 90, 1})),
            TestModel::data("rot_keys", reals({0, 0.7071068f, 0, 0.7071068f, 0}))});
    const auto animated = test.addFrame("animated", {test.addTriangle()}, {},
                                        {TestModel::reference("anim", {keys}), matrix});
    test.roots = {test.addFrame("root", {test.addTriangle()}, {}, {matrix}),
                  test.addFrame("", {}, {animated})};
    const Model model = readGood(test);
    REQUIRE(model.parts.size() == 2);
    checkPlace(model.parts[0].vertices[1].position, {1, 5, 3});
    checkPlace(model.parts[0].vertices[0].normal, {0, 0, -1});
    checkPlace(model.parts[1].vertices[0].position, {7, 8, 9});
    checkPlace(model.parts[1].vertices[2].position, {7, 8, 7});
}

TEST_CASE("Helper parts for the original's engine are left out")
{
    TestModel test;
    const auto below = test.addFrame("below", {test.addTriangle()});
    const auto shown = test.addFrame("shown", {test.addTriangle()});
    test.roots = {test.addFrame("[OCC]wall", {test.addTriangle()}, {below}),
                  test.addFrame("invis07", {test.addTriangle()}, {shown})};
    const Model model = readGood(test);
    REQUIRE(model.parts.size() == 1);
    CHECK(model.parts[0].name == "shown");
    CHECK(model.parts[0].number == 1);
}

TEST_CASE("Materials are read once and shared")
{
    TestModel test;
    const auto integerField = [](const std::string &name, const std::vector<std::int32_t> &values) {
        return TestModel::Field{name, Type::Int32, 4, integers(values)};
    };
    const auto addMaterial = [&](const std::vector<std::int32_t> &states,
                                 const std::vector<std::int32_t> &values, TestModel::Object more) {
        const auto creator = test.add("AnarchyTexCreator_t", {integerField("type", {1010004}),
                                                              integerField("inst", {4711})});
        const auto texture = test.add("FAFTexture_t", {TestModel::reference("creator", {creator})});
        more.push_back(integerField("rst_type", states));
        more.push_back(integerField("rst_value", values));
        more.push_back(TestModel::reference("tch_text", {texture}));
        return test.add("FAFMaterial_t", {
                TestModel::text("name", "glass"),
                {"diff", Type::Color, 12, reals({0.1f, 0.2f, 0.3f})},
                {"opac", Type::Float, 4, reals({0.5f})},
                TestModel::reference("delta_state", {test.add("RDeltaState", std::move(more))})});
    };
    const auto glass = addMaterial({14, 22, 27}, {0, 1, 1}, {});
    const auto glow = addMaterial({27, 20}, {1, 2}, {});
    const auto leaves = addMaterial({15, 24}, {1, 128}, {});
    const auto window = addMaterial({27}, {1}, {integerField("tstm_count", {2}),
                                                integerField("tst_type", {2, 4}),
                                                integerField("tst_value", {0x22, 1})});
    test.roots = {test.addFrame("all", {test.addTriangle(glass), test.addTriangle(glow),
                                        test.addTriangle(leaves), test.addTriangle(window),
                                        test.addTriangle(glass), test.addTriangle()})};
    const Model model = readGood(test);
    REQUIRE(model.parts.size() == 6);
    REQUIRE(model.materials.size() == 5);
    CHECK(model.parts[4].material == model.parts[0].material);

    const auto &first = model.materials[model.parts[0].material];
    CHECK(first.name == "glass");
    CHECK(first.textures == std::vector<std::uint32_t>{4711});
    CHECK(first.diffuse == std::array{0.1f, 0.2f, 0.3f});
    CHECK(first.opacity == 0.5f);
    CHECK(first.blend == Model::Blend::Alpha);
    CHECK(first.twoSided);
    CHECK_FALSE(first.hidesWhatIsBehind);
    CHECK(first.cutoff == 0);
    CHECK(model.materials[model.parts[1].material].blend == Model::Blend::Add);
    CHECK(model.materials[model.parts[2].material].blend == Model::Blend::None);
    CHECK(model.materials[model.parts[2].material].cutoff == 128);
    CHECK(model.materials[model.parts[3].material].alphaIsLight);
    CHECK(model.materials[model.parts[3].material].blend == Model::Blend::None);
    CHECK(model.materials[model.parts[5].material].textures.empty());
}

TEST_CASE("Damaged models are refused")
{
    std::string error;

    SECTION("cut off")
    {
        TestModel test;
        test.roots = {test.addFrame("part", {test.addTriangle()})};
        const std::string record = test.record();
        REQUIRE(read(record, error));
        for (std::size_t size = 0; size < record.size(); ++size) {
            CAPTURE(size);
            error.clear();
            CHECK_FALSE(read(record.substr(0, size), error));
            CHECK_FALSE(error.empty());
        }
    }
    SECTION("a corner without a vertex")
    {
        TestModel test;
        test.roots = {test.addFrame("part", {test.addTriangle(-1, 3)})};
        CHECK_FALSE(read(test.record(), error));
    }
    SECTION("frames in a circle")
    {
        TestModel test;
        test.roots = {test.addFrame("", {}, {0})};
        CHECK_FALSE(read(test.record(), error));
    }
    SECTION("another version")
    {
        TestModel test;
        std::string record = test.record();
        record[12] = 4;
        CHECK_FALSE(read(record, error));
    }
}

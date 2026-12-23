// SPDX-License-Identifier: GPL-3.0-only
#include "fall_water.h"

#include "fall_water_kernels.h"
#include "liquid_shape.h"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/texture2drd.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <set>

namespace neweden {

namespace {

using RD = godot::RenderingDevice;

constexpr std::uint32_t GroupSize = 64; // as in the kernels
constexpr double StepSeconds = 1.0 / 120;
constexpr int MostSteps = 3; // a frame; slower frames let the water run slower

// The simulation's settings, after The Fluid Toy's 3D defaults.
constexpr float Radius = 0.2f;
constexpr float TargetDensity = 630;
constexpr float Pressure = 288;
constexpr float NearPressure = 2.15f;
constexpr float Viscosity = 0.01f;
constexpr float Damping = 0.3f;
constexpr float Gravity = -9.81f;
constexpr float LipSpeed = 2; // metres a second
constexpr float LipDepth = 0.15f; // metres of water flowing over the lip

enum Kernel { Move, Hash, Sort, Offsets, Density, PressureForce, ViscosityForce, Update, Kernels };

const char *kernelSource(Kernel kernel)
{
    switch (kernel) {
    case Move:
        return FallWaterMove;
    case Hash:
        return FallWaterHash;
    case Sort:
        return FallWaterSort;
    case Offsets:
        return FallWaterOffsets;
    case Density:
        return FallWaterDensity;
    case PressureForce:
        return FallWaterPressure;
    case ViscosityForce:
        return FallWaterViscosity;
    case Update:
    case Kernels:
        break;
    }
    return FallWaterUpdate;
}

template<typename T>
godot::PackedByteArray bytesOf(std::span<const T> values)
{
    godot::PackedByteArray bytes;
    bytes.resize(std::int64_t(values.size_bytes()));
    if (!values.empty())
        std::memcpy(bytes.ptrw(), values.data(), values.size_bytes());
    return bytes;
}

// The middle of its lip, x and z.
std::array<float, 2> lipOf(const FallGuide &guide)
{
    const float along = guide.profile.front()[0];
    const float across = (guide.widths.front().left + guide.widths.front().right) / 2;
    return {guide.way[0] * along - guide.way[1] * across,
            guide.way[1] * along + guide.way[0] * across};
}

std::vector<FallGuide> waterFalls(std::span<const WaterTriangle> water,
                                  const PlayfieldGround &ground)
{
    const std::vector<WaterTriangle> marked = markSteepWater(water);
    std::set<std::uint32_t> kinds;
    for (const WaterTriangle &triangle : marked) {
        if ((triangle.type & ~1u) != StillLiquid::Lava)
            kinds.insert(triangle.type & ~1u);
    }
    std::vector<FallGuide> falls;
    for (const std::uint32_t kind : kinds) {
        for (FallGuide &guide : findFallGuides(marked, kind, &ground)) {
            if (guide.profile.size() >= 2 && !guide.widths.empty())
                falls.push_back(std::move(guide));
        }
    }
    return falls;
}

} // namespace

struct FallWater::Settings
{
    std::uint32_t count;
    float dt;
    float gravity;
    float radius;
    float targetDensity;
    float pressure;
    float nearPressure;
    float viscosity;
    float damping;
    std::uint32_t groupWidth;
    std::uint32_t groupHeight;
    std::uint32_t stepIndex;
    float way[2];
    float drainLevel;
    float lipSpeed;
    std::uint32_t profileCount;
    std::uint32_t widthCount;
    float cellSize;
    std::uint32_t gridWidth;
    std::uint32_t gridHeight;
    std::uint32_t frame;
    std::uint32_t textureSide;
    float beyond;
    std::uint32_t release;
    std::uint32_t unused[3];
};

void FallWater::_bind_methods()
{
}

FallWater::~FallWater()
{
    freeAll();
}

void FallWater::freeAll()
{
    if (!m_device)
        return;
    // Pipelines and uniform sets go with what they were made from.
    for (const godot::RID &shader : m_shaders)
        m_device->free_rid(shader);
    for (const godot::RID &buffer : m_buffers)
        m_device->free_rid(buffer);
    if (m_shown.is_valid())
        m_device->free_rid(m_shown);
    m_shaders.clear();
    m_pipelines.clear();
    m_sets.clear();
    m_buffers.clear();
    m_shown = {};
}

bool FallWater::load(std::span<const WaterTriangle> water, const PlayfieldGround &ground,
                     std::array<float, 2> near, std::uint32_t count, std::string &error)
{
    if (count == 0)
        return true;
    const std::vector<FallGuide> falls = waterFalls(water, ground);
    if (falls.empty())
        return true;
    const auto nearest = std::ranges::min_element(falls, {}, [&near](const FallGuide &guide) {
        const std::array<float, 2> lip = lipOf(guide);
        return std::hypot(lip[0] - near[0], lip[1] - near[1]);
    });
    const FallGuide &fall = *nearest;

    m_device = godot::RenderingServer::get_singleton()->get_rendering_device();
    if (!m_device) {
        error = "simulated water needs the Forward+ or Mobile renderer";
        return false;
    }
    m_count = std::max<std::uint32_t>(std::bit_ceil(count), GroupSize * 2);
    m_side = 1;
    while (std::uint64_t(m_side) * m_side < m_count)
        m_side *= 2;
    m_way = fall.way;
    m_profileCount = std::uint32_t(fall.profile.size());
    m_widthCount = std::uint32_t(fall.widths.size());
    m_drainLevel = fall.poolLevel ? *fall.poolLevel - 0.3f : fall.profile.back()[1] - 2;
    m_beyond = fall.profile.back()[0] + 4;
    m_cellSize = ground.cellSize;
    m_gridWidth = ground.gridWidth;
    m_gridHeight = ground.gridHeight;

    // All wait to begin with, and flow over the lip at the rate its width lets through: a sheet
    // LipDepth deep at LipSpeed, TargetDensity particles to the cubic metre.
    const FallGuide::Width &lip = fall.widths.front();
    m_rate = (lip.right - lip.left) * LipDepth * LipSpeed * TargetDensity;
    const std::vector<std::array<float, 4>> positions(m_count, {0, -100000, 0, 0});
    std::vector<std::array<float, 2>> profile = fall.profile;
    std::vector<std::array<float, 4>> widths;
    for (const FallGuide::Width &width : fall.widths)
        widths.push_back({width.along, width.left, width.right, 0});
    const std::vector<std::array<float, 4>> zeros(m_count);

    const auto buffer = [this](const godot::PackedByteArray &bytes) {
        const godot::RID rid = m_device->storage_buffer_create(std::uint32_t(bytes.size()), bytes);
        m_buffers.push_back(rid);
        return rid;
    };
    const godot::RID positionBuffer = buffer(bytesOf(std::span<const std::array<float, 4>>(positions)));
    const godot::RID predictedBuffer = buffer(bytesOf(std::span<const std::array<float, 4>>(positions)));
    const godot::RID velocityBuffer = buffer(bytesOf(std::span<const std::array<float, 4>>(zeros)));
    const godot::RID densityBuffer =
            buffer(bytesOf(std::span<const std::array<float, 4>>(zeros).first(m_count / 2)));
    const godot::RID entryBuffer = buffer(bytesOf(std::span<const std::array<float, 4>>(zeros)));
    const godot::RID offsetBuffer =
            buffer(bytesOf(std::span<const std::array<float, 4>>(zeros).first(m_count / 4)));
    const godot::RID profileBuffer = buffer(bytesOf(std::span<const std::array<float, 2>>(profile)));
    const godot::RID widthBuffer = buffer(bytesOf(std::span<const std::array<float, 4>>(widths)));
    const godot::RID heightBuffer = buffer(bytesOf(std::span<const float>(ground.heights)));
    const godot::RID releasedBuffer =
            buffer(bytesOf(std::span<const std::array<float, 4>>(zeros).first(1)));

    godot::Ref<godot::RDTextureFormat> format;
    format.instantiate();
    format->set_format(RD::DATA_FORMAT_R32G32B32A32_SFLOAT);
    format->set_width(m_side);
    format->set_height(m_side);
    format->set_usage_bits(RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT
                           | RD::TEXTURE_USAGE_CAN_UPDATE_BIT);
    godot::Ref<godot::RDTextureView> view;
    view.instantiate();
    m_shown = m_device->texture_create(format, view);

    const std::array<godot::RID, 9> storage{positionBuffer, predictedBuffer, velocityBuffer,
                                            densityBuffer, entryBuffer,   offsetBuffer,
                                            profileBuffer,  widthBuffer,  heightBuffer};
    for (int kernel = 0; kernel < Kernels; ++kernel) {
        godot::Ref<godot::RDShaderSource> source;
        source.instantiate();
        source->set_language(RD::SHADER_LANGUAGE_GLSL);
        source->set_stage_source(RD::SHADER_STAGE_COMPUTE,
                                 godot::String(FallWaterCommon) + kernelSource(Kernel(kernel)));
        const godot::Ref<godot::RDShaderSPIRV> code = m_device->shader_compile_spirv_from_source(source);
        const godot::String problem = code.is_valid()
                ? code->get_stage_compile_error(RD::SHADER_STAGE_COMPUTE)
                : godot::String("no result");
        if (!problem.is_empty()) {
            error = "a simulated water kernel doesn't compile: " + std::string(problem.utf8().get_data());
            freeAll();
            return false;
        }
        const godot::RID shader = m_device->shader_create_from_spirv(code);
        m_shaders.push_back(shader);
        m_pipelines.push_back(m_device->compute_pipeline_create(shader));

        godot::TypedArray<godot::Ref<godot::RDUniform>> uniforms;
        for (std::size_t binding = 0; binding < storage.size(); ++binding) {
            godot::Ref<godot::RDUniform> uniform;
            uniform.instantiate();
            uniform->set_uniform_type(RD::UNIFORM_TYPE_STORAGE_BUFFER);
            uniform->set_binding(std::int32_t(binding));
            uniform->add_id(storage[binding]);
            uniforms.push_back(uniform);
        }
        godot::Ref<godot::RDUniform> image;
        image.instantiate();
        image->set_uniform_type(RD::UNIFORM_TYPE_IMAGE);
        image->set_binding(std::int32_t(storage.size()));
        image->add_id(m_shown);
        uniforms.push_back(image);
        godot::Ref<godot::RDUniform> released;
        released.instantiate();
        released->set_uniform_type(RD::UNIFORM_TYPE_STORAGE_BUFFER);
        released->set_binding(std::int32_t(storage.size()) + 1);
        released->add_id(releasedBuffer);
        uniforms.push_back(released);
        m_sets.push_back(m_device->uniform_set_create(uniforms, shader, 0));
        if (!m_pipelines.back().is_valid() || !m_sets.back().is_valid()) {
            error = "a simulated water kernel can't be set up";
            freeAll();
            return false;
        }
    }

    // The dots: one point for each particle, which the shader moves to where it is.
    godot::Ref<godot::Texture2DRD> shown;
    shown.instantiate();
    shown->set_texture_rd_rid(m_shown);
    const godot::Ref<godot::Shader> dots =
            godot::ResourceLoader::get_singleton()->load("res://fall_water_dots.gdshader");
    if (dots.is_null()) {
        error = "fall_water_dots.gdshader is missing";
        freeAll();
        return false;
    }
    godot::Ref<godot::ShaderMaterial> material;
    material.instantiate();
    material->set_shader(dots);
    material->set_shader_parameter("positions", shown);
    material->set_shader_parameter("side", std::int32_t(m_side));
    godot::PackedVector3Array points;
    points.resize(m_count);
    godot::Array arrays;
    arrays.resize(godot::Mesh::ARRAY_MAX);
    arrays[godot::Mesh::ARRAY_VERTEX] = points;
    godot::Ref<godot::ArrayMesh> mesh;
    mesh.instantiate();
    mesh->add_surface_from_arrays(godot::Mesh::PRIMITIVE_POINTS, arrays);
    mesh->surface_set_material(0, material);
    auto *instance = memnew(godot::MeshInstance3D);
    instance->set_mesh(mesh);
    constexpr float Far = 100000;
    instance->set_custom_aabb(godot::AABB({-Far, -Far, -Far}, {2 * Far, 2 * Far, 2 * Far}));
    instance->set_cast_shadows_setting(godot::GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
    add_child(instance);

    const std::array<float, 2> lipMiddle = lipOf(fall);
    godot::UtilityFunctions::print(godot::vformat(
            "Fall water: %d particles on the fall at %.0f, %.0f, %.0f m high, %.0f released a second",
            std::int64_t(m_count), lipMiddle[0], lipMiddle[1],
            fall.profile.front()[1] - fall.profile.back()[1], m_rate));
    return true;
}

void FallWater::_process(double seconds)
{
    if (m_pipelines.empty())
        return;
    godot::RenderingServer::get_singleton()->call_on_render_thread(
            callable_mp(this, &FallWater::step).bind(seconds));
}

void FallWater::step(double seconds)
{
    const int steps = std::clamp(int(std::lround(seconds / StepSeconds)), 1, MostSteps);
    Settings settings{m_count,     float(StepSeconds), Gravity,      Radius,
                      TargetDensity, Pressure,        NearPressure, Viscosity,
                      Damping,     0,                  0,            0,
                      {m_way[0], m_way[1]},             m_drainLevel, LipSpeed,
                      m_profileCount, m_widthCount,   m_cellSize,   m_gridWidth,
                      m_gridHeight, m_frame,          m_side,       m_beyond,
                      0,           {0, 0, 0}};
    godot::PackedByteArray constants;
    constants.resize(sizeof(Settings));
    const std::uint32_t groups = m_count / GroupSize;
    const std::uint32_t stages = std::uint32_t(std::countr_zero(m_count));

    const std::int64_t list = m_device->compute_list_begin();
    const auto run = [&](Kernel kernel, std::uint32_t groupCount) {
        settings.frame = m_frame;
        std::memcpy(constants.ptrw(), &settings, sizeof(Settings));
        m_device->compute_list_bind_compute_pipeline(list, m_pipelines[kernel]);
        m_device->compute_list_bind_uniform_set(list, m_sets[kernel], 0);
        m_device->compute_list_set_push_constant(list, constants, sizeof(Settings));
        m_device->compute_list_dispatch(list, groupCount, 1, 1);
        m_device->compute_list_add_barrier(list);
    };
    for (int s = 0; s < steps; ++s) {
        ++m_frame;
        m_toRelease += m_rate * StepSeconds;
        settings.release = std::uint32_t(m_toRelease);
        m_toRelease -= float(settings.release);
        run(Move, groups);
        settings.release = 0;
        run(Hash, groups);
        for (std::uint32_t stage = 0; stage < stages; ++stage) {
            for (std::uint32_t index = 0; index <= stage; ++index) {
                settings.groupWidth = 1u << (stage - index);
                settings.groupHeight = 2 * settings.groupWidth - 1;
                settings.stepIndex = index;
                run(Sort, groups / 2);
            }
        }
        run(Offsets, groups);
        run(Density, groups);
        run(PressureForce, groups);
        run(ViscosityForce, groups);
        run(Update, groups);
    }
    m_device->compute_list_end();
}

} // namespace neweden

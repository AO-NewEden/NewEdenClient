// SPDX-License-Identifier: GPL-3.0-only
#include "river_water.h"

#include "river_water_kernels.h"
#include "shallow_water.h"

#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include <cmath>
#include <cstring>
#include <span>
#include <utility>

namespace neweden {

namespace {

using RD = godot::RenderingDevice;

constexpr std::uint32_t GroupSize = 64; // as in the kernels
constexpr float MostLeft = 0.1f; // seconds that may be left to run
constexpr float Free = -1e30f; // as in the kernels: the level of a cell that isn't held

enum Kernel { Fastest, Plan, Sides, Change, Kernels };

constexpr std::array<const char *, Kernels> KernelSources{RiverWaterFastest, RiverWaterPlan,
                                                          RiverWaterSides, RiverWaterChange};

template<typename T>
godot::PackedByteArray bytesOf(const std::vector<T> &values)
{
    godot::PackedByteArray bytes;
    bytes.resize(std::int64_t(values.size() * sizeof(T)));
    std::memcpy(bytes.ptrw(), values.data(), values.size() * sizeof(T));
    return bytes;
}

} // namespace

struct RiverWater::Settings
{
    std::uint32_t columns;
    std::uint32_t rows;
    float cell;
    float added;
    float most;
    float gravity;
    float roughness;
    float fastest;
    float foamSpreads;
    float foamFromPressing;
    float foamFromSteepness;
    float foamFades;
};

void RiverWater::_bind_methods()
{
}

RiverWater::~RiverWater()
{
    freeAll();
}

void RiverWater::freeAll()
{
    if (!m_device)
        return;
    // Pipelines and uniform sets go with what they were made from.
    for (const godot::RID &shader : m_shaders)
        m_device->free_rid(shader);
    for (const godot::RID &buffer : m_buffers)
        m_device->free_rid(buffer);
    m_shaders.clear();
    m_buffers.clear();
    m_pipelines.clear();
    m_sets = {};
    m_cells = {};
}

bool RiverWater::load(godot::RenderingDevice *device, const RiverGrid &grid, std::string &error)
{
    if (!device) {
        error = "simulated water needs the Forward+ or Mobile renderer";
        return false;
    }
    freeAll();
    m_device = device;
    m_columns = grid.columns;
    m_rows = grid.rows;
    m_cellSize = grid.cellSize;
    m_flip = 0;

    const ShallowWater start = startWater(grid);
    std::vector<ShallowWater::Cell> cells;
    static_assert(sizeof(ShallowWater::Cell) == 4 * sizeof(float), "the kernels read it as a vec4");
    cells.reserve(grid.ground.size());
    for (std::uint32_t row = 0; row < m_rows; ++row) {
        for (std::uint32_t column = 0; column < m_columns; ++column)
            cells.push_back(start.cell(column, row));
    }
    std::vector<float> held = grid.held;
    for (float &level : held) {
        if (std::isnan(level))
            level = Free;
    }

    const auto buffer = [this](const godot::PackedByteArray &bytes) {
        const godot::RID rid = m_device->storage_buffer_create(std::uint32_t(bytes.size()), bytes);
        m_buffers.push_back(rid);
        return rid;
    };
    constexpr std::size_t SidesFloats = 20; // a cell's Sides in the kernels
    const godot::RID groundBuffer = buffer(bytesOf(grid.ground));
    const godot::RID heldBuffer = buffer(bytesOf(held));
    m_cells = {buffer(bytesOf(cells)), buffer(bytesOf(cells))};
    const godot::RID sidesBuffer = buffer(bytesOf(std::vector<float>(cells.size() * SidesFloats)));
    const godot::RID timeBuffer = buffer(bytesOf(std::vector<float>(4)));

    for (const char *kernel : KernelSources) {
        godot::Ref<godot::RDShaderSource> source;
        source.instantiate();
        source->set_language(RD::SHADER_LANGUAGE_GLSL);
        source->set_stage_source(RD::SHADER_STAGE_COMPUTE, godot::String(RiverWaterCommon) + kernel);
        const godot::Ref<godot::RDShaderSPIRV> code = m_device->shader_compile_spirv_from_source(source);
        const godot::String problem = code.is_valid()
                ? code->get_stage_compile_error(RD::SHADER_STAGE_COMPUTE)
                : godot::String("no result");
        if (!problem.is_empty()) {
            error = "a river water kernel doesn't compile: " + std::string(problem.utf8().get_data());
            freeAll();
            return false;
        }
        const godot::RID shader = m_device->shader_create_from_spirv(code);
        m_shaders.push_back(shader);
        m_pipelines.push_back(m_device->compute_pipeline_create(shader));
        for (std::size_t flip = 0; flip < m_sets.size(); ++flip) {
            const std::array<godot::RID, 6> storage{groundBuffer,      heldBuffer,  m_cells[flip],
                                                    m_cells[1 - flip], sidesBuffer, timeBuffer};
            godot::TypedArray<godot::Ref<godot::RDUniform>> uniforms;
            for (std::size_t binding = 0; binding < storage.size(); ++binding) {
                godot::Ref<godot::RDUniform> uniform;
                uniform.instantiate();
                uniform->set_uniform_type(RD::UNIFORM_TYPE_STORAGE_BUFFER);
                uniform->set_binding(std::int32_t(binding));
                uniform->add_id(storage[binding]);
                uniforms.push_back(uniform);
            }
            m_sets[flip].push_back(m_device->uniform_set_create(uniforms, shader, 0));
            if (!m_pipelines.back().is_valid() || !m_sets[flip].back().is_valid()) {
                error = "a river water kernel can't be set up";
                freeAll();
                return false;
            }
        }
    }
    return true;
}

void RiverWater::_process(double seconds)
{
    if (m_pipelines.empty())
        return;
    godot::RenderingServer::get_singleton()->call_on_render_thread(
            callable_mp(this, &RiverWater::advance).bind(seconds));
}

void RiverWater::advance(double seconds)
{
    static_assert(sizeof(Settings) <= 128 && sizeof(Settings) % 16 == 0,
                  "push constants are at most 128 bytes, in steps of 16");
    if (m_pipelines.empty())
        return;
    const ShallowWater::Settings water;
    Settings settings{};
    settings.columns = m_columns;
    settings.rows = m_rows;
    settings.cell = m_cellSize;
    settings.most = MostLeft;
    settings.gravity = water.gravity;
    settings.roughness = water.roughness;
    settings.fastest = water.fastest;
    settings.foamSpreads = water.foamSpreads;
    settings.foamFromPressing = water.foamFromPressing;
    settings.foamFromSteepness = water.foamFromSteepness;
    settings.foamFades = water.foamFades;
    godot::PackedByteArray constants;
    constants.resize(sizeof(Settings));
    const std::uint32_t groups = (m_columns * m_rows + GroupSize - 1) / GroupSize;

    const std::int64_t list = m_device->compute_list_begin();
    for (int step = 0; step < MostSteps; ++step) {
        settings.added = step == 0 ? float(seconds) : 0;
        std::memcpy(constants.ptrw(), &settings, sizeof(Settings));
        for (std::size_t kernel = 0; kernel < Kernels; ++kernel) {
            m_device->compute_list_bind_compute_pipeline(list, m_pipelines[kernel]);
            m_device->compute_list_bind_uniform_set(list, m_sets[m_flip][kernel], 0);
            m_device->compute_list_set_push_constant(list, constants, sizeof(Settings));
            m_device->compute_list_dispatch(list, kernel == Plan ? 1 : groups, 1, 1);
            m_device->compute_list_add_barrier(list);
        }
        m_flip = 1 - m_flip;
    }
    m_device->compute_list_end();
}

void RiverWater::settle()
{
    constexpr double Advance = 1.0 / 60; // seconds: a frame's, as foam depends on the steps' length
    constexpr int Advances = 600; // between two looks at the water: ten seconds of it
    constexpr int MostLooks = 30; // a river that never comes to rest is shown as it is by then
    constexpr float Moved = 0.01f; // metres
    constexpr std::size_t StillMoving = 1000; // one wet cell in this many may still be moving
    if (m_pipelines.empty())
        return;
    // Reading the water has the device do all that it was given before.
    const auto look = [this] {
        const godot::PackedByteArray bytes = m_device->buffer_get_data(cells());
        std::vector<ShallowWater::Cell> water(std::size_t(bytes.size())
                                              / sizeof(ShallowWater::Cell));
        std::memcpy(water.data(), bytes.ptr(), water.size() * sizeof(ShallowWater::Cell));
        return water;
    };
    std::vector<ShallowWater::Cell> before = look();
    for (int looks = 0; looks < MostLooks; ++looks) {
        for (int i = 0; i < Advances; ++i)
            advance(Advance);
        std::vector<ShallowWater::Cell> now = look();
        std::size_t wet = 0;
        std::size_t moving = 0;
        for (std::size_t i = 0; i < now.size(); ++i) {
            wet += now[i].depth > 0;
            moving += std::abs(now[i].depth - before[i].depth) > Moved;
        }
        if (moving * StillMoving <= wet)
            return;
        before = std::move(now);
    }
}

} // namespace neweden

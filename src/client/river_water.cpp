// SPDX-License-Identifier: GPL-3.0-only
#include "river_water.h"

#include "river_water_kernels.h"

#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <span>
#include <utility>

namespace neweden {

namespace {

using RD = godot::RenderingDevice;

constexpr std::uint32_t GroupSize = 64; // as in the kernels
constexpr float MostLeft = 0.1f; // seconds that may be left to run
// Seconds between two times that the water runs on: a little less than a frame of a 60 Hz screen, so
// that it runs on every one there. Quicker frames show it as it was.
constexpr double Between = 0.013;
constexpr int FirstSteps = 2; // that every advance() runs; the others only if time is left
constexpr float Free = -1e30f; // as in the kernels: a cell that isn't held or refilled
constexpr float Outlet = -2e30f; // as in the kernels: one that the water beside it leaves into

enum Kernel { Fastest, Plan, Sides, Change, Picture, Kernels };

constexpr std::array<const char *, Kernels> KernelSources{
        RiverWaterFastest, RiverWaterPlan, RiverWaterSides, RiverWaterChange, RiverWaterPicture};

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
    std::uint32_t place[2];
    float refill;
    float leaves;
    float foamFromRising;
    float backsUp;
    float drains;
    float foamFromStriking;
    std::uint32_t decides;
    float runsAt;
    float hurries;
    float unused;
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

bool RiverWater::load(godot::RenderingDevice *device, const RiverGrid &grid,
                      const godot::RID &picture, std::array<std::uint32_t, 2> place,
                      std::string &error)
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
    m_place = place;
    m_flip = 0;

    const ShallowWater start = startWater(grid);
    std::vector<ShallowWater::Cell> cells;
    static_assert(sizeof(ShallowWater::Cell) == 4 * sizeof(float), "the kernels read it as a vec4");
    cells.reserve(grid.ground.size());
    for (std::uint32_t row = 0; row < m_rows; ++row) {
        for (std::uint32_t column = 0; column < m_columns; ++column)
            cells.push_back(start.cell(column, row));
    }
    const auto orFree = [](float level) { return std::isnan(level) ? Free : level; };
    std::vector<float> held;
    std::vector<std::array<float, 4>> refilled, ways; // as the kernels have them
    for (std::size_t cell = 0; cell < grid.ground.size(); ++cell) {
        held.push_back(grid.held[cell] == ShallowWater::Outlet ? Outlet : orFree(grid.held[cell]));
        refilled.push_back({orFree(grid.refilled[cell]),
                            (grid.runs[cell] ? 1.0f : 0.0f) + grid.obstructed[cell] / 2,
                            grid.poured[cell],
                            std::sqrt(grid.striking[cell]) *ShallowWater::Settings().foamFromPouring});
        ways.push_back({grid.ways[cell][0], grid.ways[cell][1], grid.speeds[cell], 0});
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
    const godot::RID refilledBuffer = buffer(bytesOf(refilled));
    const godot::RID waysBuffer = buffer(bytesOf(ways));
    const godot::PackedByteArray noGroups = bytesOf(std::vector<std::uint32_t>{0, 1, 1});
    m_groups = m_device->storage_buffer_create(std::uint32_t(noGroups.size()), noGroups,
                                               RD::STORAGE_BUFFER_USAGE_DISPATCH_INDIRECT);
    m_buffers.push_back(m_groups);
    // Not all rivers run on in the same frame, or that one would take much longer than the others.
    m_waiting = Between * std::fmod(double(m_place[0] + m_place[1]) * 0.618034, 1.0);

    for (std::size_t kernel = 0; kernel < Kernels; ++kernel) {
        godot::Ref<godot::RDShaderSource> source;
        source.instantiate();
        source->set_language(RD::SHADER_LANGUAGE_GLSL);
        source->set_stage_source(RD::SHADER_STAGE_COMPUTE,
                                 godot::String(RiverWaterCommon) + KernelSources[kernel]);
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
            const std::array<godot::RID, 8> storage{groundBuffer,      heldBuffer,  m_cells[flip],
                                                    m_cells[1 - flip], sidesBuffer, timeBuffer,
                                                    refilledBuffer,    waysBuffer};
            godot::TypedArray<godot::Ref<godot::RDUniform>> uniforms;
            for (std::size_t binding = 0; binding < storage.size(); ++binding) {
                godot::Ref<godot::RDUniform> uniform;
                uniform.instantiate();
                uniform->set_uniform_type(RD::UNIFORM_TYPE_STORAGE_BUFFER);
                uniform->set_binding(std::int32_t(binding));
                uniform->add_id(storage[binding]);
                uniforms.push_back(uniform);
            }
            if (kernel == Picture || kernel == Plan) {
                godot::Ref<godot::RDUniform> uniform;
                uniform.instantiate();
                uniform->set_uniform_type(kernel == Picture ? RD::UNIFORM_TYPE_IMAGE
                                                            : RD::UNIFORM_TYPE_STORAGE_BUFFER);
                uniform->set_binding(std::int32_t(storage.size()));
                uniform->add_id(kernel == Picture ? picture : m_groups);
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
    m_waiting += seconds;
    if (m_waiting < Between)
        return;
    godot::RenderingServer::get_singleton()->call_on_render_thread(
            callable_mp(this, &RiverWater::advance).bind(m_waiting));
    m_waiting = 0;
}

void RiverWater::advance(double seconds)
{
    run(seconds, true);
}

void RiverWater::run(double seconds, bool draws)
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
    settings.foamFromRising = water.foamFromRising;
    settings.foamFromStriking = water.foamFromStriking;
    settings.foamFades = water.foamFades;
    settings.refill = water.refill;
    settings.backsUp = water.backsUp;
    settings.drains = water.drains;
    settings.leaves = water.leaves;
    settings.runsAt = water.runsAt;
    settings.hurries = water.hurries;
    settings.place[0] = m_place[0];
    settings.place[1] = m_place[1];
    godot::PackedByteArray constants;
    constants.resize(sizeof(Settings));
    const auto groupsFor = [](std::uint32_t items) { return (items + GroupSize - 1) / GroupSize; };
    const std::uint32_t groups = groupsFor(m_columns * m_rows);

    const std::int64_t list = m_device->compute_list_begin();
    // For so many groups, or for as many as the plan has set if that's 0.
    const auto dispatch = [&](Kernel kernel, std::uint32_t count) {
        m_device->compute_list_bind_compute_pipeline(list, m_pipelines[kernel]);
        m_device->compute_list_bind_uniform_set(list, m_sets[m_flip][kernel], 0);
        m_device->compute_list_set_push_constant(list, constants, sizeof(Settings));
        if (count > 0)
            m_device->compute_list_dispatch(list, count, 1, 1);
        else
            m_device->compute_list_dispatch_indirect(list, m_groups, 0);
        m_device->compute_list_add_barrier(list);
    };
    static_assert((MostSteps - FirstSteps) % 2 == 0, "skipped, they have to leave m_flip as it was");
    for (int step = 0; step < MostSteps; ++step) {
        settings.added = step == 0 ? float(seconds) : 0;
        settings.decides = step == FirstSteps - 1 ? 1 : 0;
        std::memcpy(constants.ptrw(), &settings, sizeof(Settings));
        const std::uint32_t count = step < FirstSteps ? groups : 0;
        dispatch(Fastest, count);
        dispatch(Plan, 1);
        dispatch(Sides, count);
        dispatch(Change, count);
        m_flip = 1 - m_flip;
    }
    if (draws)
        dispatch(Picture, groupsFor((m_columns + 1) * (m_rows + 1)));
    m_device->compute_list_end();
}

std::vector<ShallowWater::Cell> RiverWater::cells() const
{
    if (m_pipelines.empty())
        return {};
    // Reading the water has the device do all that it was given before.
    const godot::PackedByteArray bytes = m_device->buffer_get_data(m_cells[m_flip]);
    std::vector<ShallowWater::Cell> water(std::size_t(bytes.size()) / sizeof(ShallowWater::Cell));
    std::memcpy(water.data(), bytes.ptr(), water.size() * sizeof(ShallowWater::Cell));
    return water;
}

void RiverWater::settle(double longest)
{
    using Clock = std::chrono::steady_clock;
    const Clock::time_point started = Clock::now();
    constexpr double Advance = 1.0 / 60; // seconds
    constexpr int Advances = 600; // between two looks at the water: ten seconds of it
    constexpr int MostLooks = 30; // a river that never comes to rest is shown as it is by then
    constexpr float Moved = 0.01f; // metres
    constexpr float Foamed = 0.05f; // foam drifts on long after the water's level is at rest
    constexpr std::size_t StillMoving = 1000; // one wet cell in this many may still be moving
    // Cells moved on by one advance() that the device gets at a time: more would keep it from
    // drawing the desktop meanwhile, and the driver gives up on work that takes seconds.
    constexpr std::size_t AtOnce = 15'000'000;
    if (m_pipelines.empty())
        return;
    const std::size_t batch = std::max<std::size_t>(AtOnce / (std::size_t(m_columns) * m_rows), 1);
    std::vector<ShallowWater::Cell> before = cells();
    for (int looks = 0; looks < MostLooks; ++looks) {
        std::vector<ShallowWater::Cell> now;
        for (std::size_t done = 0; done < Advances; done += batch) {
            for (std::size_t i = done; i < std::min<std::size_t>(done + batch, Advances); ++i)
                run(Advance, false);
            now = cells();
        }
        std::size_t wet = 0;
        std::size_t moving = 0;
        for (std::size_t i = 0; i < now.size(); ++i) {
            wet += now[i].depth > 0;
            moving += std::abs(now[i].depth - before[i].depth) > Moved
                    || std::abs(now[i].foam - before[i].foam) > Foamed;
        }
        if (moving * StillMoving <= wet
            || std::chrono::duration<double>(Clock::now() - started).count() >= longest)
            break;
        before = std::move(now);
    }
    run(0, true);
}

} // namespace neweden

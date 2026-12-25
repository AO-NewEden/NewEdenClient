// SPDX-License-Identifier: GPL-3.0-only
#include "fall_water.h"

#include "fall_water_kernels.h"

#include <godot_cpp/classes/light3d.hpp>
#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/reflection_probe.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <set>

namespace neweden {

namespace {

using RD = godot::RenderingDevice;

constexpr std::uint32_t GroupSize = 64; // as in the kernels
constexpr double StepSeconds = 1.0 / 120;
constexpr int MostSteps = 3; // a frame; slower frames let the water run slower

// The simulation's settings. Iterations as EA's pbmpm and Breakpoint; the relaxation is EA's
// liquid relaxation for 2D scaled to 3D, where it adds to three axes' volume instead of two.
constexpr std::uint32_t Iterations = 5;
constexpr float Relaxation = 1.0f;
constexpr float Viscosity = 0.01f;
constexpr float PerCell = 8; // particles in a cell of water at rest, as the kernels' PER_CELL
constexpr float FallSpeed = 6.5f; // metres a second its ripples run down at
constexpr float LipSpeed = 2; // metres a second, of water that comes from no simulated river
constexpr float LeastDepth = 0.3f; // metres of it on the lip
constexpr float Gravity = 9.81f;

// Of the particles, on their way down at a time if they fell freely. Rock and the pool hold some up.
constexpr double InAir = 0.55;
constexpr float InletCells = 2; // before the lip that the river's water comes in at
constexpr float LeastCell = 0.25f; // metres
constexpr double MostNodes = 100'000; // of the grid
constexpr float MostSpread = 10; // metres to each side that water may spread as it falls
constexpr float Past = 2; // metres past where it lands that the water still counts
constexpr float Before = 2; // metres before the lip that the sheet takes over from the river's surface
constexpr float Margin = 3; // cells around the water in the grid's box
constexpr float DrainCells = 1.5f; // under the pool's surface, where water drains away
constexpr float SameLip = 2; // metres apart, within which two falls' lips are the same fall's
constexpr float MapPerCell = 2; // density map points along each of a grid cell's sides
// Of the density map's 630 at rest, where the sheet finds the water's front: the ray march's
// level (WaterLevel in fluid_surface_effect.cpp).
constexpr float SheetLevel = 200;
constexpr std::uint32_t LiquidLayer = 2; // the render layer the liquids are in, as liquid_surface.cpp's
constexpr float FrontReach = 1.5f; // metres farther out than in the row above the water's front is looked for
constexpr float ProbeMargin = 40; // metres around the fall's box that its reflection probe covers
constexpr float ProbeReach = 400; // metres from it that the probe sees
constexpr float WidestLip = 40; // metres to each side that the lip's water is followed over low ground
constexpr float LipStep = 0.5f; // metres between the places its ground is looked at
constexpr float IntoRock = 1.5f; // metres into the rock beside the water that the sheet's sides lie
constexpr float Plunge = 1; // metres under the pool's surface that the sheet goes on
constexpr float FilmOnRock = 0.15f; // metres out from the rock that the sheet lies where it's thin
constexpr std::size_t BrinkRows = 6; // rows past the lip that the sheet's bend over it reaches
constexpr int BrinkPasses = 8; // times the rows around the lip are evened out
constexpr int FrontPasses = 6; // times the sheet's distance from the cliff is evened out
constexpr int ClearPasses = 8; // times how far the sheet stands clear of the rock is evened out
constexpr float FreeOfRock = 1.4f; // metres clear of it from which it falls free, as white_clear.x
constexpr float SharpestFold = 1.5f; // metres out for each across, of a sheet that still faces outwards
constexpr float WidestSide = 2; // metres in from its side that water which falls free can fray
constexpr float FrayedPart = 0.15f; // of its width, at the most, on each side
constexpr float SheetThick = 0.5f; // metres that its sides go back where it stands clear of the rock
constexpr float RiverEnds = 1.5f; // metres fallen, over which the river's own heights stop counting

// A half float's value.
float halfToFloat(std::uint16_t half)
{
    const std::uint32_t sign = std::uint32_t(half >> 15) << 31;
    const std::uint32_t exponent = (half >> 10) & 0x1f;
    const std::uint32_t mantissa = half & 0x3ff;
    std::uint32_t bits;
    if (exponent == 0)
        return (sign ? -1.0f : 1.0f) * std::ldexp(float(mantissa), -24);
    if (exponent == 31)
        bits = sign | 0x7f800000u | (mantissa << 13);
    else
        bits = sign | ((exponent + 112) << 23) | (mantissa << 13);
    return std::bit_cast<float>(bits);
}

enum Kernel {
    GridUpdate,
    Particles,
    Stretch,
    DensityMap,
    Kernels
};

const char *kernelSource(Kernel kernel)
{
    switch (kernel) {
    case GridUpdate:
        return FallWaterGridUpdate;
    case Particles:
        return FallWaterParticles;
    case Stretch:
        return FallWaterStretch;
    case DensityMap:
    case Kernels:
        break;
    }
    return FallWaterDensityMap;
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

} // namespace

struct FallWater::Settings
{
    std::uint32_t count;
    float dt;
    std::uint32_t iteration;
    std::uint32_t iterations;
    std::uint32_t frame;
    std::uint32_t strips;
    std::uint32_t serial;
    float groundCell;
    std::uint32_t groundWidth;
    std::uint32_t groundHeight;
    float way[2];
    float drainLevel;
    float lip;
    float inlet;
    float beyond;
    float corner[3];
    float cell;
    std::uint32_t gridSize[3];
    std::uint32_t flip;
    float relaxation;
    float viscosity;
    float mapCell;
    std::uint32_t mapSize[3];
    float pool;
    std::uint32_t quota;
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
    if (m_surface.is_valid()) {
        m_surface->showParticles({}, 0);
        m_surface->showWater({}, {}, 0, {}, 0);
    }
    if (!m_device)
        return;
    // The uniform sets go with what they were made from.
    for (const godot::RID &buffer : m_buffers)
        m_device->free_rid(buffer);
    if (m_map.is_valid())
        m_device->free_rid(m_map);
    m_map = {};
    m_sets.clear();
    m_buffers.clear();
}

std::vector<WaterFall> FallWater::findFalls(std::span<const WaterTriangle> water,
                                            const PlayfieldGround &ground)
{
    const std::vector<WaterTriangle> marked = markSteepWater(water);
    std::set<std::uint32_t> kinds;
    for (const WaterTriangle &triangle : marked) {
        const std::uint32_t still = triangle.type & ~1u;
        if (still != StillLiquid::Lava && still != StillLiquid::ExitMarker)
            kinds.insert(still);
    }
    std::vector<WaterFall> falls;
    for (const std::uint32_t kind : kinds) {
        for (FallGuide &guide : findFallGuides(marked, kind, &ground)) {
            if (guide.profile.size() < 2 || guide.widths.empty())
                continue;
            // The same fall can be found among more than one kind of water: it's simulated once.
            const std::array<float, 2> lip = lipOf(guide);
            const bool known = std::ranges::any_of(falls, [&lip](const WaterFall &one) {
                const std::array<float, 2> other = lipOf(one.guide);
                return std::hypot(other[0] - lip[0], other[1] - lip[1]) < SameLip;
            });
            if (!known)
                falls.push_back({kind, std::move(guide)});
        }
    }
    return falls;
}

std::shared_ptr<const FallKernels> FallKernels::create(const PlayfieldGround &ground,
                                                       std::string &error)
{
    std::shared_ptr<FallKernels> kernels(new FallKernels);
    kernels->device = godot::RenderingServer::get_singleton()->get_rendering_device();
    if (!kernels->device) {
        error = "simulated water needs the Forward+ or Mobile renderer";
        return nullptr;
    }
    kernels->ground.cellsAcross = ground.cellsAcross;
    kernels->ground.cellsDown = ground.cellsDown;
    kernels->ground.cellSize = ground.cellSize;
    kernels->ground.gridWidth = ground.gridWidth;
    kernels->ground.gridHeight = ground.gridHeight;
    kernels->ground.heights = ground.heights;
    const godot::PackedByteArray heights = bytesOf(std::span<const float>(ground.heights));
    kernels->heights =
            kernels->device->storage_buffer_create(std::uint32_t(heights.size()), heights);
    for (int kernel = 0; kernel < Kernels; ++kernel) {
        godot::Ref<godot::RDShaderSource> source;
        source.instantiate();
        source->set_language(RD::SHADER_LANGUAGE_GLSL);
        source->set_stage_source(RD::SHADER_STAGE_COMPUTE,
                                 godot::String(FallWaterCommon) + kernelSource(Kernel(kernel)));
        const godot::Ref<godot::RDShaderSPIRV> code =
                kernels->device->shader_compile_spirv_from_source(source);
        const godot::String problem = code.is_valid()
                ? code->get_stage_compile_error(RD::SHADER_STAGE_COMPUTE)
                : godot::String("no result");
        if (!problem.is_empty()) {
            error = "a simulated water kernel doesn't compile: " + std::string(problem.utf8().get_data());
            return nullptr;
        }
        kernels->shaders.push_back(kernels->device->shader_create_from_spirv(code));
        kernels->pipelines.push_back(
                kernels->device->compute_pipeline_create(kernels->shaders.back()));
        if (!kernels->pipelines.back().is_valid()) {
            error = "a simulated water kernel can't be set up";
            return nullptr;
        }
    }
    return kernels;
}

FallKernels::~FallKernels()
{
    if (!device)
        return;
    for (const godot::RID &shader : shaders)
        device->free_rid(shader);
    if (heights.is_valid())
        device->free_rid(heights);
}

bool FallWater::load(const WaterFall &falling, const std::shared_ptr<const FallKernels> &kernels,
                     std::uint32_t playfield, std::uint32_t count, double longest,
                     std::string &error)
{
    using Clock = std::chrono::steady_clock;
    const Clock::time_point started = Clock::now();
    // Where rock below the lip holds much of the water up, there is more of it than falls: then each
    // particle has to carry more, so that some are always left to come in.
    for (const double inAir : {InAir, InAir / 3, InAir / 9}) {
        if (!setUp(falling, kernels, playfield, count, inAir, error))
            return false;
        const std::chrono::duration<double> taken = Clock::now() - started;
        godot::RenderingServer::get_singleton()->call_on_render_thread(
                callable_mp(this, &FallWater::runOn).bind(longest - taken.count()));
        if (!m_runsShort)
            break;
    }
    return true;
}

bool FallWater::setUp(const WaterFall &falling, const std::shared_ptr<const FallKernels> &kernels,
                      std::uint32_t playfield, std::uint32_t count, double inAir,
                      std::string &error)
{
    freeAll();
    m_kernels = kernels;
    m_device = kernels->device;
    const PlayfieldGround &ground = kernels->ground;
    FallGuide fall = falling.guide;
    // At the lip the water is as wide as the ground lets it: out to where the ground rises above
    // the river's level on either side, whatever width the game's fall was drawn with. Simulated
    // water already has its own width there.
    if (falling.grid < 0) {
        const float lip = fall.profile.front()[0];
        const float level = fall.profile.front()[1];
        const auto wetTo = [&](float from, float direction) {
            float across = from;
            while (std::abs(across - from) < WidestLip) {
                const float next = across + direction * LipStep;
                const float x = fall.way[0] * lip - fall.way[1] * next;
                const float z = fall.way[1] * lip + fall.way[0] * next;
                if (groundHeightAt(ground, x, z) >= level)
                    break;
                across = next;
            }
            return across;
        };
        fall.widths.front().left = wetTo(fall.widths.front().left, -1);
        fall.widths.front().right = wetTo(fall.widths.front().right, 1);
    }
    m_look = waterLookOf(falling.still, playfield);
    m_vertexLook = waterVertexLookOf(falling.still, playfield);
    m_way = fall.way;
    m_beyond = fall.profile.back()[0] + Past;

    // The water that comes over the lip, strip by strip. Where that isn't a river's, it's what
    // stands on the ground there.
    m_lip = fall.profile.front()[0];
    std::vector<LipFlow> flow = falling.flow;
    if (!(dischargeOf(flow) > 0)) {
        flow.clear();
        const float level = fall.profile.front()[1];
        const FallGuide::Width &wide = fall.widths.front();
        const int strips = int(std::max(wide.right - wide.left, 0.0f) / LipFlow::Width);
        for (int i = 0; i <= strips; ++i) {
            const float across = wide.left + float(i) * LipFlow::Width;
            const float x = fall.way[0] * m_lip - fall.way[1] * across;
            const float z = fall.way[1] * m_lip + fall.way[0] * across;
            const float depth = std::max(level - groundHeightAt(ground, x, z), LeastDepth);
            flow.push_back({across, level, depth, LipSpeed, 0});
        }
    }
    // How long it falls, and where it gets to meanwhile.
    m_pool = fall.poolLevel ? *fall.poolLevel : fall.profile.back()[1];
    float left = fall.widths.front().left;
    float right = fall.widths.front().right;
    for (const FallGuide::Width &width : fall.widths) {
        left = std::min(left, width.left);
        right = std::max(right, width.right);
    }
    float top = fall.profile.front()[1];
    for (const LipFlow &strip : flow) {
        if (strip.along > 0)
            top = std::max(top, strip.level);
    }
    m_seconds = std::sqrt(2 * std::max(top - m_pool, 0.1f) / Gravity);
    const float leftmost = left - MostSpread, rightmost = right + MostSpread;
    for (const LipFlow &strip : flow) {
        if (!(strip.along > 0))
            continue;
        const float lands = std::clamp(strip.across + strip.aside * float(m_seconds), leftmost, rightmost);
        left = std::min(left, lands);
        right = std::max(right, lands);
        m_beyond = std::max(m_beyond, m_lip + strip.along * float(m_seconds) + Past);
    }
    // The box it falls in, and its size as the grid's axes lie.
    std::array<float, 3> least{std::numeric_limits<float>::max(), m_pool,
                               std::numeric_limits<float>::max()};
    std::array<float, 3> most{std::numeric_limits<float>::lowest(), top,
                              std::numeric_limits<float>::lowest()};
    for (const float along : {m_lip, m_beyond}) {
        for (const float across : {left, right}) {
            const float x = fall.way[0] * along - fall.way[1] * across;
            const float z = fall.way[1] * along + fall.way[0] * across;
            least = {std::min(least[0], x), least[1], std::min(least[2], z)};
            most = {std::max(most[0], x), most[1], std::max(most[2], z)};
        }
    }
    // Each particle carries as much water as lets about inAir of them all carry what is on its way
    // down at any time. The rest wait, so that there is always one to come in. The cells follow
    // from that, but are never so small that there are more than about MostNodes: a trickle that
    // falls far gets fewer particles, not smaller ones.
    const double discharge = dischargeOf(flow);
    m_count = std::max<std::uint32_t>(count, GroupSize);
    const auto nodesOf = [&](float cell) {
        double nodes = 1;
        for (std::size_t axis = 0; axis < 3; ++axis)
            nodes *= (most[axis] - least[axis]) / cell + 2 * (Margin + InletCells);
        return nodes;
    };
    float smallest = LeastCell;
    while (nodesOf(smallest) > MostNodes)
        smallest *= 1.05f;
    m_cell = smallest;
    for (int pass = 0; pass < 4; ++pass) { // the water in the inlet counts too
        const double seconds = m_seconds + InletCells * m_cell / speedOf(flow);
        m_cell = std::max(float(std::cbrt(discharge * seconds * PerCell / (m_count * inAir))), smallest);
    }
    m_inlet = InletCells * m_cell;
    m_perStep = discharge * StepSeconds * PerCell / std::pow(double(m_cell), 3);
    m_due = 0;
    m_serial = 0;
    m_frame = 0;
    m_flip = 0;
    // Water drains away DrainCells under the pool's surface, so that the grid is full right up
    // to it; the pool's own surface hides what's below.
    m_drainLevel = m_pool - DrainCells * m_cell;

    // The grid: that box with the inlet and the drain, and Margin cells more on every side.
    constexpr float Around = Margin + InletCells;
    static_assert(InletCells >= DrainCells);
    for (std::size_t axis = 0; axis < 3; ++axis) {
        m_corner[axis] = least[axis] - Around * m_cell;
        m_gridSize[axis] = std::uint32_t(std::ceil((most[axis] - least[axis]) / m_cell + 2 * Around));
        m_mapSize[axis] = std::uint32_t(float(m_gridSize[axis]) * MapPerCell);
    }
    m_mapCell = m_cell / MapPerCell;

    // Its sheet: columns across the lip a map point apart, and rows on the river's surface from
    // Before the lip to it.
    m_level = fall.profile.front()[1];
    m_grid = falling.grid;
    m_edge.clear();
    m_cut = {};
    m_cut.way = fall.way;
    m_cut.along = m_lip - Before;
    m_cut.end = fall.profile.back()[0];
    m_cut.above = (m_level + m_pool) / 2;
    const auto spaced = [this](float from, float to) {
        std::vector<float> places;
        const int steps = std::max(1, int(std::ceil((to - from) / m_mapCell)));
        for (int i = 0; i <= steps; ++i)
            places.push_back(from + (to - from) * float(i) / float(steps));
        return places;
    };
    // Its outer columns lie in the rock beside the water, so that no edge of it stands in the open.
    m_cut.columns = spaced(fall.widths.front().left - IntoRock,
                           fall.widths.front().right + IntoRock);
    m_flatRows = spaced(m_cut.along, fall.profile.front()[0]);
    const std::size_t nodes = std::size_t(m_gridSize[0]) * m_gridSize[1] * m_gridSize[2];

    // The kernels' Strips.
    m_strips = std::uint32_t(flow.size());
    std::vector<std::array<float, 8>> strips;
    double sum = 0;
    for (const LipFlow &strip : flow) {
        sum += double(strip.depth) * strip.along * LipFlow::Width;
        strips.push_back({strip.across, strip.level, strip.depth, float(sum / discharge),
                          strip.along, strip.aside, LipFlow::Width, float(StepSeconds / m_perStep)});
    }

    const auto buffer = [this](const godot::PackedByteArray &bytes) {
        const godot::RID rid = m_device->storage_buffer_create(std::uint32_t(bytes.size()), bytes);
        m_buffers.push_back(rid);
        return rid;
    };
    const godot::RID positionBuffer = buffer(bytesOf(std::span<const std::array<float, 4>>(
            std::vector<std::array<float, 4>>(m_count, {0, -100000, 0, 0}))));
    const godot::RID motionBuffer = buffer(bytesOf(std::span<const std::array<float, 4>>(
            std::vector<std::array<float, 4>>(m_count, {0, 0, 0, 1}))));
    const godot::RID deformationBuffer = buffer(bytesOf(std::span<const std::array<float, 4>>(
            std::vector<std::array<float, 4>>(std::size_t(m_count) * 3))));
    const std::vector<std::int32_t> emptyGrid(nodes * 5);
    const godot::RID gridA = buffer(bytesOf(std::span<const std::int32_t>(emptyGrid)));
    const godot::RID gridB = buffer(bytesOf(std::span<const std::int32_t>(emptyGrid)));
    const godot::RID nodeBuffer = buffer(bytesOf(std::span<const std::array<float, 4>>(
            std::vector<std::array<float, 4>>(nodes))));
    const godot::RID lipBuffer = buffer(bytesOf(std::span<const std::array<float, 8>>(strips)));
    const godot::RID drawnBuffer = buffer(bytesOf(std::span<const float>(std::vector<float>(nodes))));
    m_entered = buffer(bytesOf(std::span<const std::uint32_t>(
            std::vector<std::uint32_t>(4))));

    godot::Ref<godot::RDTextureFormat> format;
    format.instantiate();
    format->set_texture_type(RD::TEXTURE_TYPE_3D);
    format->set_format(RD::DATA_FORMAT_R16G16_SFLOAT); // its volume, and how fast it runs
    format->set_width(m_mapSize[0]);
    format->set_height(m_mapSize[1]);
    format->set_depth(m_mapSize[2]);
    format->set_usage_bits(RD::TEXTURE_USAGE_STORAGE_BIT | RD::TEXTURE_USAGE_SAMPLING_BIT
                           | RD::TEXTURE_USAGE_CAN_COPY_FROM_BIT); // read back for the sheet
    godot::Ref<godot::RDTextureView> view;
    view.instantiate();
    godot::PackedByteArray empty;
    empty.resize(std::int64_t(m_mapSize[0]) * m_mapSize[1] * m_mapSize[2] * 4);
    empty.fill(0);
    godot::TypedArray<godot::PackedByteArray> data;
    data.push_back(empty);
    m_map = m_device->texture_create(format, view, data);
    if (!m_map.is_valid()) {
        error = "the water's density map can't be made";
        freeAll();
        return false;
    }

    const std::array<godot::RID, 8> storage{positionBuffer, motionBuffer, deformationBuffer,
                                            gridA,          gridB,        nodeBuffer,
                                            lipBuffer,      kernels->heights};
    for (const godot::RID &shader : kernels->shaders) {
        godot::TypedArray<godot::Ref<godot::RDUniform>> uniforms;
        for (std::size_t binding = 0; binding < storage.size(); ++binding) {
            godot::Ref<godot::RDUniform> uniform;
            uniform.instantiate();
            uniform->set_uniform_type(RD::UNIFORM_TYPE_STORAGE_BUFFER);
            uniform->set_binding(std::int32_t(binding));
            uniform->add_id(storage[binding]);
            uniforms.push_back(uniform);
        }
        godot::Ref<godot::RDUniform> map;
        map.instantiate();
        map->set_uniform_type(RD::UNIFORM_TYPE_IMAGE);
        map->set_binding(std::int32_t(storage.size()));
        map->add_id(m_map);
        uniforms.push_back(map);
        godot::Ref<godot::RDUniform> drawn;
        drawn.instantiate();
        drawn->set_uniform_type(RD::UNIFORM_TYPE_STORAGE_BUFFER);
        drawn->set_binding(std::int32_t(storage.size()) + 1);
        drawn->add_id(drawnBuffer);
        uniforms.push_back(drawn);
        godot::Ref<godot::RDUniform> entered;
        entered.instantiate();
        entered->set_uniform_type(RD::UNIFORM_TYPE_STORAGE_BUFFER);
        entered->set_binding(std::int32_t(storage.size()) + 2);
        entered->add_id(m_entered);
        uniforms.push_back(entered);
        m_sets.push_back(m_device->uniform_set_create(uniforms, shader, 0));
        if (!m_sets.back().is_valid()) {
            error = "a simulated water kernel can't be set up";
            freeAll();
            return false;
        }
    }

    // Drawn by FluidSurfaceEffect: the water by ray marching the grid's density map, and the mist
    // from where the particles are.
    m_surface.instantiate();
    m_surface->showParticles(positionBuffer, m_count);
    // With the rivers' own ripples and noise.
    auto *loader = godot::ResourceLoader::get_singleton();
    const godot::Ref<godot::Texture2D> ripples = loader->load("res://ripples.tres");
    const godot::Ref<godot::Texture2D> noise = loader->load("res://wave_noise.tres");
    if (ripples.is_null() || noise.is_null()) {
        error = "the liquids' ripples or noise are missing";
        freeAll();
        return false;
    }
    m_surface->setFlow(fall.way, FallSpeed, ripples, noise);
    m_surface->showWater(m_map, m_corner, m_mapCell,
                         {float(m_mapSize[0]) * m_mapCell, float(m_mapSize[1]) * m_mapCell,
                          float(m_mapSize[2]) * m_mapCell},
                         m_pool);
    return true;
}

void FallWater::runOn(double longest)
{
    using Clock = std::chrono::steady_clock;
    const Clock::time_point started = Clock::now();
    const auto isTimeLeft = [&] {
        return std::chrono::duration<double>(Clock::now() - started).count() < longest;
    };
    constexpr double Falls = 3; // times as long as the water takes to fall
    constexpr int AtOnce = 24; // steps that the device gets at a time, so that it can draw meanwhile
    constexpr std::uint32_t Reserve = 10; // one particle in this many should be left waiting
    const int steps = int(std::ceil(m_seconds * Falls / StepSeconds));
    m_runsShort = false;
    for (int done = 0; done < steps && !m_runsShort && isTimeLeft(); done += AtOnce) {
        run(AtOnce, false);
        // Reading it has the device do all that it was given before.
        m_runsShort = m_device->buffer_get_data(m_entered).decode_u32(0) * Reserve < m_count;
    }
    run(1, true);
}

void FallWater::_process(double seconds)
{
    if (m_sets.empty())
        return;
    godot::RenderingServer::get_singleton()->call_on_render_thread(
            callable_mp(this, &FallWater::step).bind(seconds));
}

void FallWater::setLight(float daylight, const godot::Light3D *sun)
{
    if (m_surface.is_null())
        return;
    m_surface->setSky({0.55f, 0.65f, 0.8f}, daylight);
    m_surface->setWater(m_look.colour, m_look.clear, daylight);
    if (sun && sun->is_visible_in_tree()) {
        // Towards the sun, in Godot's world, and its light.
        const godot::Vector3 towards = sun->get_global_transform().basis.get_column(2).normalized();
        m_surface->setSun({towards.x, towards.y, towards.z}, sun->get_color(),
                          float(sun->get_param(godot::Light3D::PARAM_ENERGY)));
    } else {
        m_surface->setSun({0, 1, 0}, godot::Color(0, 0, 0), 0);
    }
}

void FallWater::step(double seconds)
{
    run(std::clamp(int(std::lround(seconds / StepSeconds)), 1, MostSteps), true);
    // The sheet follows the water: a read of the map, one at a time, without waiting for it.
    if (m_sheetNode && !m_reading.exchange(true))
        m_device->texture_get_data_async(m_map, 0, callable_mp(this, &FallWater::densityRead));
}

void FallWater::run(int steps, bool draws)
{
    static_assert(sizeof(Settings) <= 128, "push constants are at most 128 bytes");
    Settings settings{};
    settings.count = m_count;
    settings.dt = float(StepSeconds);
    settings.iterations = Iterations;
    settings.strips = m_strips;
    settings.groundCell = m_kernels->ground.cellSize;
    settings.groundWidth = m_kernels->ground.gridWidth;
    settings.groundHeight = m_kernels->ground.gridHeight;
    settings.way[0] = m_way[0];
    settings.way[1] = m_way[1];
    settings.drainLevel = m_drainLevel;
    settings.lip = m_lip;
    settings.inlet = m_inlet;
    settings.beyond = m_beyond;
    settings.cell = m_cell;
    for (std::size_t axis = 0; axis < 3; ++axis) {
        settings.corner[axis] = m_corner[axis];
        settings.gridSize[axis] = m_gridSize[axis];
        settings.mapSize[axis] = m_mapSize[axis];
    }
    settings.relaxation = Relaxation;
    settings.viscosity = Viscosity;
    settings.mapCell = m_mapCell;
    settings.pool = m_pool;
    godot::PackedByteArray constants;
    constants.resize(sizeof(Settings));
    const auto groupsFor = [](std::uint64_t items) {
        return std::uint32_t((items + GroupSize - 1) / GroupSize);
    };
    const std::uint32_t particleGroups = groupsFor(m_count);
    const std::uint32_t nodeGroups =
            groupsFor(std::uint64_t(m_gridSize[0]) * m_gridSize[1] * m_gridSize[2]);

    const std::int64_t list = m_device->compute_list_begin();
    const auto dispatch = [&](Kernel kernel, std::uint32_t groupCount) {
        settings.frame = m_frame;
        settings.flip = m_flip;
        std::memcpy(constants.ptrw(), &settings, sizeof(Settings));
        m_device->compute_list_bind_compute_pipeline(list, m_kernels->pipelines[kernel]);
        m_device->compute_list_bind_uniform_set(list, m_sets[kernel], 0);
        m_device->compute_list_set_push_constant(list, constants, sizeof(Settings));
        m_device->compute_list_dispatch(list, groupCount, 1, 1);
        m_device->compute_list_add_barrier(list);
    };
    for (int s = 0; s < steps; ++s) {
        // On the first step: all those that are already on their way down.
        m_due += m_frame == 0 ? m_perStep * m_seconds / StepSeconds : m_perStep;
        ++m_frame;
        settings.serial = m_serial;
        settings.quota = std::uint32_t(m_due);
        m_serial += settings.quota;
        m_due -= settings.quota;
        for (std::uint32_t iteration = 0; iteration < Iterations; ++iteration) {
            settings.iteration = iteration;
            // The grid the particles scattered into last becomes displacement; the other empties.
            dispatch(GridUpdate, nodeGroups);
            dispatch(Particles, particleGroups);
            m_flip ^= 1u;
        }
    }
    // The water's volume for drawing, from the grid as the particles left it.
    if (draws) {
        dispatch(GridUpdate, nodeGroups);
        dispatch(Stretch, nodeGroups);
        dispatch(DensityMap, groupsFor(std::uint64_t(m_mapSize[0]) * m_mapSize[1] * m_mapSize[2]));
    }
    m_device->compute_list_end();
}

void FallWater::densityRead(const godot::PackedByteArray &bytes)
{
    callable_mp(this, &FallWater::buildSheet).call_deferred(bytes);
    m_reading = false;
}

float FallWater::volumeAt(float x, float y, float z) const
{
    // The map's points are at the middles of its cells, x first, then y, then z.
    const std::array<float, 3> at{(x - m_corner[0]) / m_mapCell - 0.5f,
                                  (y - m_corner[1]) / m_mapCell - 0.5f,
                                  (z - m_corner[2]) / m_mapCell - 0.5f};
    std::array<int, 3> low{};
    std::array<float, 3> part{};
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const float most = float(m_mapSize[axis]) - 1.001f;
        const float clamped = std::clamp(at[axis], 0.0f, most);
        low[axis] = int(std::floor(clamped));
        part[axis] = clamped - float(low[axis]);
    }
    // Each point's volume is the first of its two half floats.
    static const std::vector<float> halves = [] {
        std::vector<float> values(65536);
        for (std::uint32_t half = 0; half < values.size(); ++half)
            values[half] = halfToFloat(std::uint16_t(half));
        return values;
    }();
    const std::uint8_t *data = m_volumeBytes.ptr();
    const auto value = [this, data](int px, int py, int pz) {
        const std::size_t point = (std::size_t(pz) * m_mapSize[1] + std::size_t(py)) * m_mapSize[0]
                + std::size_t(px);
        std::uint16_t half;
        std::memcpy(&half, data + point * 4, sizeof(half));
        return halves[half];
    };
    float sum = 0;
    for (int dz = 0; dz < 2; ++dz) {
        for (int dy = 0; dy < 2; ++dy) {
            for (int dx = 0; dx < 2; ++dx) {
                const float weight = (dx ? part[0] : 1 - part[0]) * (dy ? part[1] : 1 - part[1])
                        * (dz ? part[2] : 1 - part[2]);
                sum += weight * value(low[0] + dx, low[1] + dy, low[2] + dz);
            }
        }
    }
    return sum;
}

void FallWater::drawAsSheet(const WaterCut &cut, const WaterMesh &mesh, const RiverPicture &rivers,
                            const godot::Ref<godot::ShaderMaterial> &material)
{
    if (m_surface.is_null() || material.is_null() || cut.columns.size() < 2)
        return;
    m_cut = cut;
    m_rivers = rivers;
    // The mesh's vertices along the cut, each the sheet's own in its column.
    constexpr float Same = 0.005f; // metres
    m_edge.assign(m_cut.columns.size(), std::nullopt);
    for (const WaterMesh::Vertex &vertex : mesh.vertices) {
        const float along = m_way[0] * vertex.x + m_way[1] * vertex.z;
        const float across = m_way[0] * vertex.z - m_way[1] * vertex.x;
        if (std::abs(along - m_cut.along) > Same || vertex.level < m_cut.above)
            continue;
        const auto column = std::ranges::lower_bound(m_cut.columns, across - Same);
        if (column == m_cut.columns.end() || *column > across + Same)
            continue;
        m_edge[std::size_t(column - m_cut.columns.begin())] =
                EdgeVertex{{vertex.x, vertex.level, -vertex.z}, m_rivers.cornerOf(vertex)};
    }
    if (!m_sheetNode) {
        m_sheetNode = memnew(godot::MeshInstance3D);
        m_sheetNode->set_layer_mask(LiquidLayer);
        add_child(m_sheetNode);
    }
    m_sheetNode->set_material_override(material);
    m_surface->setDrawsSurface(false);
    // What the water mirrors where the screen doesn't show it: the gorge around the fall, its
    // cliffs, banks and ground, taken once from the middle of the fall's box. Without it only
    // the sky is left there, and the water mirrors the horizon where the ground should be.
    if (!m_probe) {
        m_probe = memnew(godot::ReflectionProbe);
        add_child(m_probe);
    }
    const godot::Vector3 size(float(m_gridSize[0]) * m_cell, float(m_gridSize[1]) * m_cell,
                              float(m_gridSize[2]) * m_cell);
    m_probe->set_position({m_corner[0] + size.x / 2, m_corner[1] + size.y / 2,
                           -(m_corner[2] + size.z / 2)});
    m_probe->set_size(size + godot::Vector3(ProbeMargin, ProbeMargin, ProbeMargin) * 2);
    m_probe->set_max_distance(ProbeReach);
    m_probe->set_blend_distance(ProbeMargin); // it fades out over its margin, with no line at its box
    m_probe->set_enable_box_projection(true);
    m_probe->set_update_mode(godot::ReflectionProbe::UPDATE_ONCE);
    m_probe->set_ambient_mode(godot::ReflectionProbe::AMBIENT_DISABLED); // only what it mirrors
    m_probe->set_cull_mask(0xfffff & ~LiquidLayer); // not the water itself
    // There from the first frame on.
    buildSheet(m_device->texture_get_data(m_map, 0));
}

void FallWater::buildSheet(const godot::PackedByteArray &bytes)
{
    const std::size_t points = std::size_t(m_mapSize[0]) * m_mapSize[1] * m_mapSize[2];
    if (!m_sheetNode || std::size_t(bytes.size()) < points * 4)
        return;
    // Kept as it came: volumeAt() reads only the points it's asked for.
    m_volumeBytes = bytes;

    // Rows on the river's surface, whose own heights liquid.gdshader adds, then down the fall to
    // the pool, each where the water's front lies at that height: found from beyond the fall back
    // towards the lip.
    const std::vector<float> &columns = m_cut.columns;
    const std::size_t across = columns.size();
    std::vector<std::array<float, 3>> grid; // along, height, across
    for (std::size_t r = 0; r < m_flatRows.size(); ++r) {
        const float part = float(r) / float(m_flatRows.size() - 1);
        for (std::size_t c = 0; c < across; ++c) {
            // Out of a lake, from its level to the lip's.
            const float from = m_grid < 0 && m_edge[c] ? m_edge[c]->place.y : m_level;
            grid.push_back({m_flatRows[r], std::lerp(from, m_level, part), columns[c]});
        }
    }
    const float lip = m_flatRows.back();
    const float far = m_beyond + Margin * m_cell;
    // Each search starts where the row above ended: the rock's surface only moves out going down,
    // and the water's front only a little from one row to the next.
    std::vector<float> rockBehind; // along, for each point below the lip
    std::vector<float> rock(across, lip);
    std::vector<float> water(across, lip);
    const float step = m_mapCell * 0.5f;
    // Down into the pool: the falling water plunges under its surface, so the sheet has no edge
    // above it.
    for (float height = m_level - m_mapCell; height > m_pool - Plunge; height -= m_mapCell) {
        for (std::size_t c = 0; c < across; ++c) {
            const auto placeAt = [&](float along) {
                return std::array<float, 2>{m_way[0] * along - m_way[1] * columns[c],
                                            m_way[1] * along + m_way[0] * columns[c]};
            };
            // Never behind the rock: at the least it lies on the ground's own surface at this
            // height, as the film of water that runs over it where the fall is thin.
            while (rock[c] < far) {
                const auto [x, z] = placeAt(rock[c]);
                if (groundHeightAt(m_kernels->ground, x, z) <= height)
                    break;
                rock[c] += step;
            }
            float front = rock[c] + FilmOnRock;
            for (float along = std::min(far, std::max(water[c], front) + FrontReach); along > front;
                 along -= m_mapCell) {
                const auto [x, z] = placeAt(along);
                if (volumeAt(x, height, z) >= SheetLevel) {
                    // Found a whole step at a time; half a step farther out, if it reaches there.
                    const auto [fx, fz] = placeAt(along + step);
                    front = volumeAt(fx, height, fz) >= SheetLevel ? along + step : along;
                    break;
                }
            }
            water[c] = front;
            grid.push_back({front, height, columns[c]});
            rockBehind.push_back(rock[c]);
        }
    }
    const std::size_t rows = grid.size() / across;
    if (rows < 2)
        return;
    // Over the lip the water bends down in a curve, already dropping before it, not at a crease:
    // the rows around it are evened out down the sheet. The first row stays where it is: it's the
    // edge of the river's surface.
    const std::size_t bend = std::min(rows - 1, m_flatRows.size() + BrinkRows);
    for (int pass = 0; pass < BrinkPasses; ++pass) {
        const std::vector<std::array<float, 3>> before = grid;
        for (std::size_t r = 1; r < bend; ++r) {
            for (std::size_t c = 0; c < across; ++c) {
                for (std::size_t k = 0; k < 2; ++k) {
                    grid[r * across + c][k] = 0.5f * before[r * across + c][k]
                            + 0.25f * (before[(r - 1) * across + c][k] + before[(r + 1) * across + c][k]);
                }
            }
        }
    }

    // Below the lip, how far out the sheet lies is evened out down and across it, so that where it
    // leaves the rock for the falling water's front there is no step. Its first rows stay.
    for (int pass = 0; pass < FrontPasses; ++pass) {
        const std::vector<std::array<float, 3>> before = grid;
        for (std::size_t r = m_flatRows.size(); r + 1 < rows; ++r) {
            for (std::size_t c = 0; c < across; ++c) {
                const std::size_t left = c > 0 ? c - 1 : c;
                const std::size_t right = c + 1 < across ? c + 1 : c;
                grid[r * across + c][0] = 0.4f * before[r * across + c][0]
                        + 0.2f * (before[(r - 1) * across + c][0] + before[(r + 1) * across + c][0])
                        + 0.1f * (before[r * across + left][0] + before[r * across + right][0]);
            }
        }
    }

    // How many metres the sheet stands clear of the rock behind it, for liquid.gdshader's white
    // water: none up to the lip. Evened out, as the rock goes out in steps from ledge to ledge.
    std::vector<float> clear(grid.size(), 0.0f);
    const std::size_t belowLip = m_flatRows.size();
    for (std::size_t i = 0; i < rockBehind.size(); ++i)
        clear[belowLip * across + i] =
                std::max(grid[belowLip * across + i][0] - rockBehind[i], 0.0f);
    const auto evenOut = [&](std::vector<float> &values) {
        for (int pass = 0; pass < ClearPasses; ++pass) {
            const std::vector<float> before = values;
            for (std::size_t r = belowLip; r < rows; ++r) {
                for (std::size_t c = 0; c < across; ++c) {
                    const std::size_t left = c > 0 ? c - 1 : c;
                    const std::size_t right = c + 1 < across ? c + 1 : c;
                    const std::size_t below = std::min(r + 1, rows - 1);
                    values[r * across + c] = 0.2f
                            * (before[r * across + c] + before[(r - 1) * across + c]
                               + before[below * across + c] + before[r * across + left]
                               + before[r * across + right]);
                }
            }
        }
    };
    // How many metres in from the side of the water that falls free each point is, for the white
    // water to fray there; more in a narrow fall, which frays less far in. Beside it the sheet
    // swings back to the rock: that strip counts as its side too. Water that isn't free, or is far
    // from any that is, has no such side.
    std::vector<float> inside(grid.size(), WidestSide);
    for (std::size_t r = belowLip; r < rows; ++r) {
        // The first and the last point across that fall free, without the sharp folds there in
        // which the sheet starts back to the rock. Those further in are the water's own shape.
        const auto isClear = [&](std::size_t c) { return clear[r * across + c] > FreeOfRock; };
        const auto isFolded = [&](std::size_t c, std::size_t next) {
            return std::abs(grid[r * across + next][0] - grid[r * across + c][0])
                    > SharpestFold * std::abs(columns[next] - columns[c]);
        };
        std::size_t first = 0, last = across - 1;
        while (first < last && !isClear(first))
            ++first;
        while (last > first && !isClear(last))
            --last;
        // A narrow fall frays less far in, so that most of it stays whole.
        const float left = columns[first], right = columns[last];
        const float reach = std::clamp((right - left) * FrayedPart, m_mapCell, WidestSide);
        for (std::size_t c = first; c < last && columns[c] - left < reach; ++c) {
            if (isFolded(c, c + 1))
                first = c + 1;
        }
        for (std::size_t c = last; c > first && right - columns[c] < reach; --c) {
            if (isFolded(c, c - 1))
                last = c - 1;
        }
        const auto isFree = [&](std::size_t c) { return isClear(c) && c >= first && c <= last; };
        for (std::size_t c = 0; c < across; ++c) {
            // To the nearest point across that is the other kind.
            float nearest = isFree(c) ? std::min(columns[c] - columns.front(),
                                                 columns.back() - columns[c])
                                      : std::numeric_limits<float>::max();
            for (std::size_t other = 0; other < across; ++other) {
                if (isFree(other) != isFree(c))
                    nearest = std::min(nearest, std::abs(columns[other] - columns[c]));
            }
            inside[r * across + c] = std::clamp(
                    isFree(c) ? nearest / reach * WidestSide : nearest - WidestSide, 0.0f,
                    WidestSide);
        }
    }
    evenOut(clear);
    evenOut(inside);

    // In Godot's world; each corner's normal from its neighbours, facing up and out.
    const auto place = [this](const std::array<float, 3> &point) {
        const auto &[along, height, side] = point;
        return godot::Vector3(m_way[0] * along - m_way[1] * side, height,
                              -(m_way[1] * along + m_way[0] * side));
    };
    const godot::Vector3 out(m_way[0], 0, -m_way[1]);
    // One vertex for each point of the grid, written straight into the arrays; and four more for
    // each row below the lip, for its two sides: the water is a volume, so each side runs from the
    // front's edge back to the rock's surface, or as far as falling water is thick where it stands
    // clear of the rock.
    const std::size_t flatRows = belowLip;
    const std::size_t fallRows = rows - flatRows;
    const std::int64_t count = std::int64_t(rows * across + fallRows * 4);
    godot::PackedVector3Array positions, normals;
    godot::PackedColorArray colours;
    godot::PackedVector2Array uvs, kinds;
    godot::PackedFloat32Array custom, rivers;
    godot::PackedInt32Array indices;
    positions.resize(count);
    normals.resize(count);
    colours.resize(count);
    uvs.resize(count);
    kinds.resize(count);
    custom.resize(count * 4);
    rivers.resize(count * 4);
    godot::Vector3 *position = positions.ptrw();
    godot::Vector3 *normal = normals.ptrw();
    godot::Color *colour = colours.ptrw();
    godot::Vector2 *uv = uvs.ptrw();
    godot::Vector2 *kind = kinds.ptrw();
    float *flow = custom.ptrw();
    float *river = rivers.ptrw();
    // As high as the river's water stands there, up to the lip; that ends where it has fallen.
    const auto onRiver = [this](const std::array<float, 3> &point) {
        const auto &[along, height, side] = point;
        std::array<float, 4> corner = m_rivers.cornerOf(
                {m_way[0] * along - m_way[1] * side, m_way[1] * along + m_way[0] * side, m_level, 0,
                 m_grid});
        corner[2] *= std::clamp(1 - (m_level - height) / RiverEnds, 0.0f, 1.0f);
        return corner;
    };
    for (std::size_t i = 0; i < grid.size(); ++i)
        position[i] = place(grid[i]);
    for (std::size_t r = 0; r < rows; ++r) {
        for (std::size_t c = 0; c < across; ++c) {
            const std::size_t i = r * across + c;
            const godot::Vector3 side = position[r * across + std::min(c + 1, across - 1)]
                    - position[r * across + (c > 0 ? c - 1 : 0)];
            const godot::Vector3 down = position[std::min(r + 1, rows - 1) * across + c]
                    - position[(r > 0 ? r - 1 : 0) * across + c];
            godot::Vector3 facing = side.cross(down).normalized();
            if (facing.y + facing.dot(out) < 0)
                facing = -facing;
            normal[i] = facing;
            colour[i] = m_vertexLook.colour;
            // How far it has fallen below the river's level, for liquid.gdshader to lay its
            // pattern down the face as it does along the river.
            uv[i] = {0, std::max(m_level - grid[i][1], 0.0f)};
            kind[i] = m_vertexLook.kind;
            flow[i * 4] = m_way[0];
            flow[i * 4 + 1] = -m_way[1];
            flow[i * 4 + 2] = clear[i];
            flow[i * 4 + 3] = inside[i];
            std::ranges::copy(onRiver(grid[i]), river + i * 4);
        }
    }
    // The first row is the river's surface's own vertices.
    for (std::size_t c = 0; c < across; ++c) {
        if (!m_edge[c])
            continue;
        position[c] = m_edge[c]->place;
        normal[c] = {0, 1, 0};
        uv[c] = {0, 0};
        std::ranges::copy(m_edge[c]->river, river + c * 4);
    }
    // The sides: for each row below the lip, the front's edge and the rock behind it, on the left
    // and on the right, facing sideways.
    const godot::Vector3 leftwards = (place({0, 0, 0}) - place({0, 0, 1})).normalized();
    for (std::size_t k = 0; k < fallRows; ++k) {
        const std::size_t r = flatRows + k;
        for (std::size_t side = 0; side < 2; ++side) {
            const std::size_t edge = r * across + (side == 0 ? 0 : across - 1);
            const float rockThere = rockBehind[k * across + (side == 0 ? 0 : across - 1)];
            const float behind =
                    std::min(std::max(rockThere, grid[edge][0] - SheetThick), grid[edge][0]);
            for (std::size_t back = 0; back < 2; ++back) {
                const std::size_t i = rows * across + k * 4 + side * 2 + back;
                position[i] = back ? place({behind, grid[edge][1], grid[edge][2]}) : position[edge];
                normal[i] = side == 0 ? leftwards : -leftwards;
                colour[i] = m_vertexLook.colour;
                uv[i] = uv[edge];
                kind[i] = m_vertexLook.kind;
                flow[i * 4] = m_way[0];
                flow[i * 4 + 1] = -m_way[1];
                flow[i * 4 + 2] = clear[edge];
                flow[i * 4 + 3] = inside[edge];
                std::copy_n(river + edge * 4, 4, river + i * 4);
            }
        }
    }
    // Two triangles for each square of it, turned to face the way its corners' normals do:
    // Godot's front faces wind clockwise seen from in front.
    const std::size_t sideSquares = fallRows > 0 ? (fallRows - 1) * 2 : 0;
    indices.resize(std::int64_t(((rows - 1) * (across - 1) + sideSquares) * 6));
    std::int32_t *index = indices.ptrw();
    for (std::size_t k = 0; k + 1 < fallRows; ++k) {
        for (std::size_t side = 0; side < 2; ++side) {
            const auto a = std::int32_t(rows * across + k * 4 + side * 2);
            const std::int32_t b = a + 1, d = a + 4, e = a + 5;
            const bool flip = (position[b] - position[a]).cross(position[d] - position[a])
                                      .dot(normal[a]) > 0;
            for (const std::int32_t corner :
                 {a, flip ? d : b, flip ? b : d, d, flip ? e : b, flip ? b : e})
                *index++ = corner;
        }
    }
    for (std::size_t r = 0; r + 1 < rows; ++r) {
        for (std::size_t c = 0; c + 1 < across; ++c) {
            const auto a = std::int32_t(r * across + c), b = std::int32_t((r + 1) * across + c),
                       d = std::int32_t(r * across + c + 1), e = std::int32_t((r + 1) * across + c + 1);
            const bool flip = (position[b] - position[a]).cross(position[d] - position[a])
                                      .dot(normal[a]) > 0;
            for (const std::int32_t corner :
                 {a, flip ? d : b, flip ? b : d, d, flip ? e : b, flip ? b : e})
                *index++ = corner;
        }
    }
    godot::Array arrays;
    arrays.resize(godot::Mesh::ARRAY_MAX);
    arrays[godot::Mesh::ARRAY_VERTEX] = positions;
    arrays[godot::Mesh::ARRAY_NORMAL] = normals;
    arrays[godot::Mesh::ARRAY_TEX_UV] = uvs;
    arrays[godot::Mesh::ARRAY_TEX_UV2] = kinds;
    arrays[godot::Mesh::ARRAY_COLOR] = colours;
    arrays[godot::Mesh::ARRAY_CUSTOM0] = custom;
    arrays[godot::Mesh::ARRAY_CUSTOM1] = rivers;
    arrays[godot::Mesh::ARRAY_INDEX] = indices;
    godot::Ref<godot::ArrayMesh> mesh;
    mesh.instantiate();
    mesh->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays, {}, {},
                                  std::uint64_t(godot::Mesh::ARRAY_CUSTOM_RGBA_FLOAT)
                                                  << godot::Mesh::ARRAY_FORMAT_CUSTOM0_SHIFT
                                          | std::uint64_t(godot::Mesh::ARRAY_CUSTOM_RGBA_FLOAT)
                                                  << godot::Mesh::ARRAY_FORMAT_CUSTOM1_SHIFT);
    m_sheetNode->set_mesh(mesh);
}

} // namespace neweden

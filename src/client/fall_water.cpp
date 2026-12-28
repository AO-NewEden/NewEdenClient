// SPDX-License-Identifier: GPL-3.0-only
#include "fall_water.h"

#include "fall_water_kernels.h"

#include <godot_cpp/classes/camera3d.hpp>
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
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>
#include <set>

namespace neweden {

namespace {

using RD = godot::RenderingDevice;

constexpr std::uint32_t GroupSize = 64; // as in the kernels
constexpr double StepSeconds = 1.0 / 120;
constexpr int MostSteps = 3; // a frame; slower frames let the water run slower
constexpr std::uint32_t MistPieces = 512; // in the air at the most, besides the water's particles

// The simulation's settings. Iterations as EA's pbmpm and Breakpoint; the relaxation is EA's
// liquid relaxation for 2D scaled to 3D, where it adds to three axes' volume instead of two.
constexpr std::uint32_t Iterations = 5;
constexpr float Relaxation = 1.0f;
constexpr float Viscosity = 0.01f;
constexpr float PerCell = 8; // particles in a cell of water at rest, as the kernels' PER_CELL
constexpr float FallSpeed = 6.5f; // metres a second its ripples run down at
constexpr float Gravity = 9.81f;
constexpr float GroundFriction = 0.166f; // for each metre that water slides, as the kernels' FRICTION

// Of the particles, on their way down at a time if they fell freely. Rock and the pool hold some up.
constexpr double InAir = 0.55;
constexpr float InletCells = 2; // before the lip that the river's water comes in at
constexpr float LeastCell = 0.25f; // metres
constexpr double MostNodes = 100'000; // of the grid
constexpr float MostSpread = 10; // metres to each side that water may spread as it falls
constexpr float Past = 2; // metres past where it lands that the water still counts
// Metres before the lip that the sheet takes over from the river's surface: two of the river's cells,
// as the last one before the drop is pulled down by it.
constexpr float Before = 4;
constexpr float Margin = 3; // cells around the water in the grid's box
constexpr float DrainCells = 1.5f; // under the pool's surface, where water drains away
constexpr float SameLip = 2; // metres apart, within which two falls' lips are the same fall's
constexpr float MapPerCell = 2; // density map points along each of a grid cell's sides
// Of the density map's 630 at rest, where the sheet finds the water's front: the ray march's
// level (WaterLevel in fluid_surface_effect.cpp).
constexpr float SheetLevel = 200;
constexpr float ThinnedPart = 0.5f; // of that level, down to which water already falling free is followed
constexpr std::uint32_t LiquidLayer = 2; // the render layer the liquids are in, as liquid_surface.cpp's
constexpr float FrontReach = 1.5f; // metres farther out than in the row above the water's front is looked for
constexpr float ProbeMargin = 40; // metres around the fall's box that its reflection probe covers
constexpr float ProbeReach = 400; // metres from it that the probe sees
// Metres into the rock beside the water that the sheet's sides lie: water that comes over at an angle
// drifts that way as it falls, and has to stay within them.
constexpr float IntoRock = 3.5f;
constexpr float Buried = 2.5f; // metres into the ground that they go past the last of the water
constexpr float GoesIn = 1; // metres deeper that they go for each metre away from it
constexpr float Plunge = 1; // metres under the pool's surface that the sheet goes on
constexpr float FilmOnRock = 0.15f; // metres out from the rock that the sheet lies where it's thin
constexpr float HeldWithin = 4; // metres past the lip within which a bank keeps water from falling
constexpr float WholeWhite = 3.6f; // metres clear of the rock at which it's all white, as white_clear.y
// Metres down the rock over which water that runs down it breaks up.
constexpr float TumblesFrom = 0.5f, TumblesTo = 6;
constexpr float SideRound = 1; // metres that its side goes on for while it turns back into the rock
constexpr float WidestToBank = 6; // metres from the last of the water to a bank that it reaches
constexpr float IntoBank = 1; // metres that the sheet goes on into that
constexpr float Parts = 1.2f; // metres between two columns, from which there's no water between them
constexpr float FlatRock = 0.35f; // metres down for each along it, under which water isn't broken up
constexpr std::size_t InWater = 4; // columns in from the last with water, where the river has its level
constexpr float LeastOver = 0.35f; // metres of water on a ledge before the lip
constexpr int LedgePasses = 6; // times the way over that is evened out
constexpr int StartPasses = 200; // times how fast and deep water comes over the lip is evened out
constexpr std::size_t BrinkRows = 6; // rows past the lip that the sheet's bend over it reaches
constexpr int BrinkPasses = 8; // times the rows around the lip are evened out
constexpr int FrontPasses = 6; // times the sheet's distance from the cliff is evened out
constexpr int LevelPasses = 4; // times the water's level along the lip is evened out
constexpr float MostThick = 8; // metres from the falling water's front that its back is looked for
constexpr float IntoCliff = 0.1f; // metres into the rock behind it that its back lies at the most
constexpr int ThickPasses = 3; // times how thick it is is evened out
constexpr int ClearPasses = 8; // times how far the sheet stands clear of the rock is evened out
constexpr int SidePasses = 12; // times where its sides are is evened out down the fall
constexpr float SideSlope = 0.8f; // metres that its sides draw in at the most, for each metre down
constexpr float FreeOfRock = 1.4f; // metres clear of it from which it falls free, as white_clear.x
// How sharply its front curves back to its sides: the parabola's metres back for each metre across,
// squared. More in a fall so narrow that it couldn't come back within this part of its width.
constexpr float Roundness = 0.25f;
constexpr float RoundedPart = 0.4f;
constexpr int SideColumns = 4; // from its side inwards, whose back is where a free side ends
constexpr int DownPasses = 12; // times how far out it lies is evened out from row to row
constexpr float SettleSeconds = 1; // that the sheet takes to follow the water where it moves
constexpr int AroundPasses = 4; // times how far it is around the water is evened out down the fall
constexpr float WidestSide = 2; // metres in from its side that water which falls free can fray
constexpr std::size_t StrayPart = 4; // as many times narrower than the fall, drops beside it are stray
constexpr float FrayedPart = 0.15f; // of its width, at the most, on each side
constexpr float LeastThick = 0.3f; // metres of falling water from its front to its back
constexpr float RiverEnds = 1.5f; // metres fallen, over which the river's own heights stop counting

float sq(float x)
{
    return x * x;
}

// How far a place is on the way from the one before it to the one after it, from 0 to 1. They aren't
// all as far apart, and what is evened out by turns alone would have steps where two are close.
float partBetween(const std::vector<float> &places, std::size_t i)
{
    const float apart = places[i + 1] - places[i - 1];
    return apart > 0 ? (places[i] - places[i - 1]) / apart : 0.5f;
}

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
    Mist,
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
    case Mist:
        return FallWaterMist;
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

// How long the water in the middle of a fall takes from the lip down to the pool, or past where it
// ends: falling freely, and sliding along the ground where it meets it, as the kernels' particles do.
double secondsDown(const PlayfieldGround &ground, const FallGuide &fall, std::span<const LipFlow> flow,
                   float pool, float beyond)
{
    constexpr double Longest = 20; // seconds: slower water than that only seeps
    constexpr float Slope = 0.25f; // metres to each side that the ground's slope is taken over
    const float across = (fall.widths.front().left + fall.widths.front().right) / 2;
    const auto groundAt = [&](float along) {
        return groundHeightAt(ground, fall.way[0] * along - fall.way[1] * across,
                              fall.way[1] * along + fall.way[0] * across);
    };
    float along = fall.profile.front()[0], height = fall.profile.front()[1];
    float out = speedOf(flow), down = 0; // metres a second
    double seconds = 0;
    for (; seconds < Longest && height > pool && along < beyond; seconds += StepSeconds) {
        down += Gravity * float(StepSeconds);
        along += out * float(StepSeconds);
        height -= down * float(StepSeconds);
        const float floor = groundAt(along);
        if (height > floor)
            continue;
        height = floor;
        // Only what runs along the ground is left of its speed, and the ground slows that.
        const float rise = (groundAt(along + Slope) - groundAt(along - Slope)) / (2 * Slope);
        const float length = std::sqrt(1 + rise * rise);
        const float sliding = (out - down * rise) / length;
        const float kept = sliding * std::max(1 - GroundFriction * std::abs(sliding) * float(StepSeconds), 0.0f);
        out = kept / length;
        down = -kept * rise / length;
    }
    return seconds;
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
    m_sheetWork.reset(); // waits for it, as it reads the others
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
    // Simulated and placed water already has its own width at the lip.
    const bool isStated = falling.grid >= 0 || !falling.flow.empty();
    const FallGuide fall = isStated ? falling.guide : widenedLip(falling.guide, ground);
    m_look = waterLookOf(falling.still, playfield);
    m_vertexLook = waterVertexLookOf(falling.still, playfield);
    m_way = fall.way;
    m_beyond = fall.profile.back()[0] + Past;

    // The water that comes over the lip, strip by strip. Where that isn't a river's, it's what
    // stands on the ground there.
    m_lip = fall.profile.front()[0];
    const std::vector<LipFlow> flow =
            dischargeOf(falling.flow) > 0 ? falling.flow : standingFlow(fall, ground);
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
    // Where it slides down a slope instead of falling freely, it takes longer.
    m_seconds = std::max(m_seconds, secondsDown(ground, fall, flow, m_pool, m_beyond));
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
    m_isOnRock.reset();
    m_cut = {};
    m_cut.way = fall.way;
    m_cut.along = m_lip - Before;
    m_cut.end = fall.profile.back()[0];
    m_cut.level = m_level;
    m_cut.above = (m_level + m_pool) / 2;
    m_cut.grid = falling.grid;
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
    m_cut.rows = spaced(m_cut.along, fall.profile.front()[0]);
    m_flow = flow;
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
            std::vector<std::array<float, 4>>(m_count + MistPieces, {0, -100000, 0, 0}))));
    const godot::RID motionBuffer = buffer(bytesOf(std::span<const std::array<float, 4>>(
            std::vector<std::array<float, 4>>(m_count + MistPieces, {0, 0, 0, 1}))));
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
    m_surface->showParticles(positionBuffer, m_count + MistPieces);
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
    if (m_sheetWork && m_sheetWork->isFinished()) {
        m_sheetWork.reset();
        showSheet(m_sheetArrays);
        m_reading = false;
    }
    // Out of view it waits as it is, or a playfield's falls would all cost as much as the one seen.
    if (m_sets.empty() || !isInView())
        return;
    godot::RenderingServer::get_singleton()->call_on_render_thread(
            callable_mp(this, &FallWater::step).bind(seconds));
}

bool FallWater::isInView() const
{
    const godot::Camera3D *camera = get_viewport()->get_camera_3d();
    if (!camera)
        return true;
    const godot::Vector3 size(float(m_gridSize[0]) * m_cell, float(m_gridSize[1]) * m_cell,
                              float(m_gridSize[2]) * m_cell);
    const godot::AABB box({m_corner[0], m_corner[1], -(m_corner[2] + size.z)}, size);
    const godot::TypedArray<godot::Plane> sides = camera->get_frustum(); // they face out of it
    for (std::int64_t i = 0; i < sides.size(); ++i) {
        const godot::Plane side = sides[i];
        if (side.is_point_over(box.get_support(-side.normal)))
            return false; // all of the box is beyond this side
    }
    return true;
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
    // Quick frames leave the water as it is until its next step is due.
    m_left += seconds;
    const int due = int(m_left / StepSeconds);
    if (due < 1)
        return;
    m_left = std::fmod(m_left, StepSeconds);
    run(std::min(due, MostSteps), true);
    // The sheet follows the water: a read of the map, one at a time, without waiting for it.
    // Where that runs down the rock, its way stays the same.
    if (m_sheetNode && !m_isOnRock.value_or(false) && !m_reading.exchange(true))
        m_device->texture_get_data_async(
                m_map, 0, callable_mp_static(&FallWater::densityRead).bind(get_instance_id()));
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
        dispatch(Mist, groupsFor(MistPieces));
    }
    // The water's volume for drawing, from the grid as the particles left it.
    if (draws) {
        dispatch(GridUpdate, nodeGroups);
        dispatch(Stretch, nodeGroups);
        dispatch(DensityMap, groupsFor(std::uint64_t(m_mapSize[0]) * m_mapSize[1] * m_mapSize[2]));
    }
    m_device->compute_list_end();
}

void FallWater::densityRead(const godot::PackedByteArray &bytes, std::uint64_t fall)
{
    callable_mp_static(&FallWater::passOn).call_deferred(bytes, fall);
}

void FallWater::passOn(const godot::PackedByteArray &bytes, std::uint64_t fall)
{
    if (auto *water = godot::Object::cast_to<FallWater>(godot::ObjectDB::get_instance(fall)))
        water->startSheet(bytes);
}

void FallWater::startSheet(const godot::PackedByteArray &bytes)
{
    // Kept as it came: volumeAt() reads only the points it's asked for.
    m_volumeBytes = bytes;
    // Beside the frames, as it takes longer than one: _process() shows it once it's done.
    m_sheetWork = std::make_unique<BackgroundWork>(
            1, [this, frame = m_frame](std::size_t) { m_sheetArrays = buildSheet(frame); });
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
    // The mesh's vertices along the cut and on the sheet's two sides from there to the lip, each the
    // sheet's own.
    constexpr float Same = 0.005f; // metres
    const std::size_t columnCount = m_cut.columns.size();
    const auto indexOf = [](const std::vector<float> &places, float place) {
        const auto found = std::ranges::lower_bound(places, place - Same);
        return found == places.end() || *found > place + Same
                ? std::nullopt
                : std::optional(std::size_t(found - places.begin()));
    };
    m_edge.assign(m_cut.rows.size() * columnCount, std::nullopt);
    for (const WaterMesh::Vertex &vertex : mesh.vertices) {
        const float along = m_way[0] * vertex.x + m_way[1] * vertex.z;
        const float across = m_way[0] * vertex.z - m_way[1] * vertex.x;
        if (vertex.level < m_cut.above)
            continue;
        const auto row = indexOf(m_cut.rows, along);
        const auto column = indexOf(m_cut.columns, across);
        if (row && column && (*row == 0 || *column == 0 || *column + 1 == columnCount))
            m_edge[*row * columnCount + *column] =
                    EdgeVertex{{vertex.x, vertex.level, -vertex.z}, m_rivers.cornerOf(vertex)};
    }
    // The level of the water at the lip in each column: between the strips that it comes over in, or
    // the nearest one's beside them. Evened out, as the strips are a few to a metre.
    std::vector<LipFlow> wet;
    std::ranges::copy_if(m_flow, std::back_inserter(wet),
                         [](const LipFlow &strip) { return strip.depth > 0; });
    m_lipLevels.clear();
    for (const float column : m_cut.columns) {
        const auto next = std::ranges::lower_bound(wet, column, {}, &LipFlow::across);
        if (wet.empty())
            m_lipLevels.push_back(m_level);
        else if (next == wet.begin() || next == wet.end())
            m_lipLevels.push_back((next == wet.end() ? wet.back() : wet.front()).level);
        else
            m_lipLevels.push_back(std::lerp((next - 1)->level, next->level,
                                            (column - (next - 1)->across)
                                                    / (next->across - (next - 1)->across)));
    }
    for (int pass = 0; pass < LevelPasses; ++pass) {
        const std::vector<float> before = m_lipLevels;
        for (std::size_t c = 1; c + 1 < columnCount; ++c)
            m_lipLevels[c] = 0.5f * before[c]
                    + 0.5f * std::lerp(before[c - 1], before[c + 1], partBetween(m_cut.columns, c));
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
    m_volumeBytes = m_device->texture_get_data(m_map, 0);
    showSheet(buildSheet(m_frame));
}

godot::Array FallWater::buildSheet(std::uint32_t frame)
{
    const std::size_t points = std::size_t(m_mapSize[0]) * m_mapSize[1] * m_mapSize[2];
    if (std::size_t(m_volumeBytes.size()) < points * 4)
        return {};

    // Rows on the river's surface, whose own heights liquid.gdshader adds, then down the fall to
    // the pool, each where the water's front lies at that height: found from beyond the fall back
    // towards the lip.
    const std::vector<float> &columns = m_cut.columns;
    const std::size_t across = columns.size();
    const std::size_t belowLip = m_cut.rows.size(); // the first row that is
    std::vector<std::array<float, 3>> grid; // along, height, across
    // The river's or the lake's level at each column: where its surface has no vertex, or one that goes
    // down inside the bank, between those beside it. The river's own height is added to it, so that a
    // lower one would stand out.
    std::vector<float> from = m_lipLevels;
    std::optional<std::size_t> known; // the last column that has one
    for (std::size_t c = 0; c < across; ++c) {
        if (!m_edge[c]
            || m_edge[c]->place.y
                    < groundHeightAt(m_kernels->ground, m_edge[c]->place.x, -m_edge[c]->place.z))
            continue;
        from[c] = m_edge[c]->place.y;
        for (std::size_t k = known ? *known + 1 : 0; k < c; ++k)
            from[k] = known ? std::lerp(from[*known], from[c],
                                        (columns[k] - columns[*known]) / (columns[c] - columns[*known]))
                            : from[c];
        known = c;
    }
    for (std::size_t k = known ? *known + 1 : across; k < across; ++k)
        from[k] = from[*known];
    for (std::size_t r = 0; r < belowLip; ++r) {
        const float part = float(r) / float(belowLip - 1);
        for (std::size_t c = 0; c < across; ++c) // from there to the lip's
            grid.push_back({m_cut.rows[r], std::lerp(from[c], m_lipLevels[c], part), columns[c]});
    }
    const std::vector<std::array<float, 3>> level = grid; // before it bends down to the fall
    const float lip = m_cut.rows.back();
    const float far = m_beyond + Margin * m_cell;
    // Each search starts where the row above ended: the rock's surface only moves out going down,
    // and the water's front only a little from one row to the next.
    std::vector<float> rockBehind; // along, for each point below the lip
    std::vector<float> thick; // metres from the water's front to its back, there
    std::vector<float> found; // metres from the rock to the front, as found there
    std::vector<float> wet; // 1 where there is water, 0 where the sheet only lies on the rock
    std::vector<float> rock(across, lip);
    std::vector<float> water(across, lip);
    const float step = m_mapCell * 0.5f;
    // Down into the pool: the falling water plunges under its surface, so the sheet has no edge
    // above it. Each column from its own level at the lip to the same depth.
    const float bottom = m_pool - Plunge;
    const float top = *std::ranges::max_element(m_lipLevels);
    const int rowsDown = std::max(int(std::ceil((top - bottom) / m_mapCell)), 1);
    for (int down = 1; down <= rowsDown; ++down) {
        for (std::size_t c = 0; c < across; ++c) {
            const float height = std::lerp(m_lipLevels[c], bottom, float(down) / float(rowsDown));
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
            // Between the last two places looked at, or the sheet would go down in ledges.
            float cliff = rock[c];
            if (cliff > lip) {
                const auto [hx, hz] = placeAt(cliff - step);
                const auto [lx, lz] = placeAt(cliff);
                const float higher = groundHeightAt(m_kernels->ground, hx, hz);
                const float lower = groundHeightAt(m_kernels->ground, lx, lz);
                if (higher > height && lower < higher)
                    cliff -= step * std::clamp((height - lower) / (higher - lower), 0.0f, 1.0f);
            }
            float front = cliff + FilmOnRock;
            // Under the pool's surface the drops drain away, so there it goes on as it came in.
            if (height < m_pool && down > 1) {
                front = std::max(front, water[c]);
                grid.push_back({front, height, columns[c]});
                rockBehind.push_back(cliff);
                found.push_back(front - cliff);
                thick.push_back(float(thick[thick.size() - across]));
                wet.push_back(float(wet[wet.size() - across]));
                continue;
            }
            float beyond = 0; // the volume at the place before, a step farther out
            float most = 0, mostAt = front;
            bool isFound = false;
            for (float along = std::min(far, std::max(water[c], front) + FrontReach); along > front;
                 along -= m_mapCell) {
                const auto [x, z] = placeAt(along);
                const float volume = volumeAt(x, height, z);
                if (volume >= SheetLevel) {
                    if (beyond < SheetLevel)
                        along += m_mapCell * (volume - SheetLevel) / std::max(volume - beyond, 1.0f);
                    front = along;
                    isFound = true;
                    break;
                }
                if (volume > most) {
                    most = volume;
                    mostAt = along;
                }
                beyond = volume;
            }
            // Water thins out as it falls faster. Where it came down clear of the rock it goes on so,
            // where the most of it is, instead of ending in the air.
            if (!isFound && down > 1 && most >= SheetLevel * ThinnedPart
                && found[found.size() - across] > FreeOfRock) {
                front = mostAt;
                isFound = true;
            }
            wet.push_back(isFound ? 1.0f : 0.0f);
            water[c] = front;
            grid.push_back({front, height, columns[c]});
            rockBehind.push_back(cliff);
            found.push_back(front - cliff);
            float back = front - LeastThick;
            while (back > front - MostThick) {
                const auto [x, z] = placeAt(back);
                if (volumeAt(x, height, z) < SheetLevel)
                    break;
                back -= m_mapCell;
            }
            thick.push_back(front - back);
        }
    }
    const std::size_t rows = grid.size() / across;
    if (rows < 2 || across < 2)
        return {};
    // Where the drops are changes from one reading to the next, most of all at the sides, where they
    // are few: the sheet would twitch with it. It follows what is found there over SettleSeconds.
    if (m_found.size() == found.size()) {
        const float newer =
                1 - std::exp(-float(double(frame - m_foundFrame) * StepSeconds) / SettleSeconds);
        for (std::size_t i = 0; i < found.size(); ++i) {
            found[i] = std::lerp(m_found[i], found[i], newer);
            thick[i] = std::lerp(m_thick[i], thick[i], newer);
            wet[i] = std::lerp(m_wet[i], wet[i], newer);
            grid[belowLip * across + i][0] = rockBehind[i] + found[i];
        }
    }
    m_found = found;
    m_thick = thick;
    m_wet = wet;
    m_foundFrame = frame;
    // The columns that water comes over the lip in. Where most of it runs down the rock, it covers that
    // as wide as it comes, though its film is too thin to be found there: only some of it falls free,
    // and the sheet mustn't be drawn in to that.
    std::size_t firstFlowing = across, lastFlowing = 0;
    for (const LipFlow &strip : m_flow) {
        // Not where a bank right before the lip is higher than the water, and holds it.
        float bank = std::numeric_limits<float>::lowest();
        for (float past = 0; past <= HeldWithin; past += LipFlow::Width) {
            const float along = lip + past;
            bank = std::max(bank, groundHeightAt(m_kernels->ground,
                                                 m_way[0] * along - m_way[1] * strip.across,
                                                 m_way[1] * along + m_way[0] * strip.across));
        }
        if (!(strip.depth > 0 && strip.along > 0) || bank >= strip.level)
            continue;
        const std::size_t column = std::min<std::size_t>(
                std::size_t(std::ranges::lower_bound(columns, strip.across) - columns.begin()), across - 1);
        firstFlowing = std::min(firstFlowing, column);
        lastFlowing = std::max(lastFlowing, column);
    }
    if (!m_isOnRock) {
        std::size_t onRock = 0, all = 0;
        for (std::size_t i = 0; i < found.size(); ++i) {
            if (i % across < firstFlowing || i % across > lastFlowing)
                continue;
            onRock += found[i] <= FreeOfRock;
            ++all;
        }
        m_isOnRock = all > 0 && onRock * 2 > all;
    }
    if (*m_isOnRock)
        return sheetOnRock({level.begin(), level.end()}, firstFlowing, lastFlowing);
    // The water falls no wider than the rock beside it lets it: where that stands out farther than
    // the water does, as the walls of a spillway, the sheet goes straight on into it instead of over
    // it, or it would lie on the banks outside. From the last column that has water, near the edge
    // of the river at the lip; in a row that has none it's the one above's.
    const std::size_t firstInside = std::min<std::size_t>(
            std::size_t(std::ranges::lower_bound(columns, columns.front() + IntoRock) - columns.begin()),
            (across - 1) / 2);
    std::array<std::vector<std::size_t>, 2> lastWet; // of each row below the lip, left and right
    for (std::size_t side = 0; side < 2; ++side) {
        const auto columnAt = [&](std::size_t inwards) { return side == 0 ? inwards : across - 1 - inwards; };
        const std::size_t farthestIn = std::min(2 * firstInside, (across - 1) / 2);
        std::vector<float> inwards(rows - belowLip, float(firstInside));
        for (std::size_t r = 0; r < inwards.size(); ++r) {
            const auto isWet = [&](std::size_t k) { return wet[r * across + columnAt(k)] > 0.5f; };
            std::size_t k = firstInside;
            while (k < farthestIn && !isWet(k))
                ++k;
            bool hasWater = isWet(k);
            for (std::size_t c = farthestIn; c < across - farthestIn && !hasWater; ++c)
                hasWater = isWet(c);
            inwards[r] = hasWater ? float(k) : inwards[r > 0 ? r - 1 : r];
        }
        for (int pass = 0; pass < SidePasses; ++pass) {
            const std::vector<float> before = inwards;
            for (std::size_t r = 0; r < inwards.size(); ++r)
                inwards[r] = 0.5f * before[r]
                        + 0.25f * (before[r > 0 ? r - 1 : r] + before[std::min(r + 1, inwards.size() - 1)]);
        }
        for (std::size_t r = 0; r < inwards.size(); ++r) {
            const auto last = std::size_t(std::lround(inwards[r]));
            lastWet[side].push_back(columnAt(last));
            const float front = grid[(belowLip + r) * across + columnAt(last)][0];
            for (std::size_t k = 0; k < last; ++k) {
                const std::size_t i = r * across + columnAt(k);
                if (found[i] <= FreeOfRock)
                    grid[belowLip * across + i][0] = std::min(grid[belowLip * across + i][0], front);
            }
        }
    }
    // Falling water has no corners. Across each stretch that stands clear of the rock, its front
    // curves back to both sides, no more sharply than a parabola does that fits under it (an opening
    // by a parabola): to the rock where the water reaches that, or to its own back where it falls
    // free of it. There the water ends, and so does the sheet.
    struct Side
    {
        float across = 0; // where it is
        float free = 0; // from 0, against the rock, to 1, in the open
        bool isKnown = false;
    };
    std::array<std::vector<Side>, 2> ends; // of each row, on the left and on the right
    ends.fill(std::vector<Side>(rows));
    const auto pastLip = [&](std::size_t r) { // from where on its sides can be free
        return std::clamp(float(r - belowLip) / float(BrinkRows) - 0.5f, 0.0f, 1.0f);
    };
    std::vector<float> under; // how high the parabola's top can be at each column of a stretch
    for (std::size_t r = belowLip; r < rows; ++r) {
        const std::size_t first = (r - belowLip) * across;
        const auto isClear = [&](std::size_t c) { return found[first + c] > FreeOfRock; };
        // Stray drops beside the fall are no part of it: a stretch much narrower than the widest.
        std::size_t widest = 0;
        for (std::size_t c = 0, wide = 0; c < across; ++c) {
            wide = isClear(c) ? wide + 1 : 0;
            widest = std::max(widest, wide);
        }
        std::size_t last = across - 1; // the last column of the last stretch
        float beyondLast = 0;
        for (std::size_t begin = 0; begin < across; ++begin) {
            if (!isClear(begin))
                continue;
            std::size_t end = begin;
            while (end + 1 < across && isClear(end + 1))
                ++end;
            const auto frontAt = [&](std::size_t c) -> float & { return grid[r * across + c][0]; };
            // What the front comes down to beyond the stretch's first or last column.
            const auto sideOf = [&](std::size_t edge, std::size_t beside, std::ptrdiff_t inwards) {
                float back = 0;
                int many = 0;
                for (std::ptrdiff_t c = std::ptrdiff_t(edge);
                     many < SideColumns && c >= std::ptrdiff_t(begin) && c <= std::ptrdiff_t(end);
                     c += inwards, ++many)
                    back += frontAt(std::size_t(c)) - thick[first + std::size_t(c)];
                back /= float(many);
                const float onRock = rockBehind[first + beside] + FilmOnRock;
                // From the one to the other bit by bit going down, or there would be a ledge.
                const float free =
                        std::clamp((back - onRock) / FreeOfRock * 2 - 1, 0.0f, 1.0f) * pastLip(r);
                return std::pair(std::lerp(onRock, back, free), free);
            };
            const std::size_t before = begin > 0 ? begin - 1 : begin;
            const std::size_t after = std::min(end + 1, across - 1);
            const auto [left, leftFree] = sideOf(begin, before, 1);
            const auto [right, rightFree] = sideOf(end, after, -1);
            float most = frontAt(begin);
            for (std::size_t c = begin; c <= end; ++c)
                most = std::max(most, frontAt(c));
            const float leftSide = columns[begin] - m_mapCell, rightSide = columns[end] + m_mapCell;
            const float height = std::max(most - std::min(left, right), 0.1f);
            const float round = std::max(Roundness,
                                         height / sq(RoundedPart * (rightSide - leftSide)));
            const float reach = std::sqrt(height / round);
            const auto near = [&](std::size_t c, const auto &visit) {
                for (std::size_t o = c + 1; o-- > begin && columns[c] - columns[o] <= reach;)
                    visit(o);
                for (std::size_t o = c + 1; o <= end && columns[o] - columns[c] <= reach; ++o)
                    visit(o);
            };
            under.assign(across, 0);
            for (std::size_t c = begin; c <= end; ++c) {
                float top = std::min(left + round * sq(columns[c] - leftSide),
                                     right + round * sq(rightSide - columns[c]));
                near(c, [&](std::size_t o) {
                    top = std::min(top, frontAt(o) + round * sq(columns[o] - columns[c]));
                });
                under[c] = top;
            }
            for (std::size_t c = begin; c <= end; ++c) {
                float front = under[c];
                near(c, [&](std::size_t o) {
                    front = std::max(front, under[o] - round * sq(columns[o] - columns[c]));
                });
                front = std::max(front, rockBehind[first + c] + FilmOnRock);
                frontAt(c) = front;
                if (leftFree > 0.5f || rightFree > 0.5f)
                    thick[first + c] = std::clamp(front - std::min(left, right), LeastThick,
                                                  std::max(thick[first + c], LeastThick));
            }
            // Its side is between the last column that stands clear of the rock and the one beside it.
            const auto sideAt = [&](std::size_t edge, std::size_t beside, float free) {
                const float clearHere = found[first + edge], clearBeside = found[first + beside];
                const float part = (clearHere - FreeOfRock) / std::max(clearHere - clearBeside, 0.01f);
                return Side{std::lerp(columns[edge], columns[beside], std::clamp(part, 0.0f, 1.0f)), free,
                            true};
            };
            if ((end - begin + 1) * StrayPart >= widest) {
                // Beyond where it's free the sheet goes on level: it ends there, and evening it out
                // must not pull it towards the rock.
                if (!ends[0][r].isKnown) {
                    ends[0][r] = sideAt(begin, before, leftFree);
                    for (std::size_t c = 0; c < begin; ++c)
                        frontAt(c) = std::lerp(frontAt(c), left, leftFree);
                }
                ends[1][r] = sideAt(end, after, rightFree);
                last = end;
                beyondLast = right;
            }
            begin = end;
        }
        for (std::size_t c = last + 1; c < across; ++c)
            grid[r * across + c][0] = std::lerp(grid[r * across + c][0], beyondLast, ends[1][r].free);
    }
    // The sides run down the fall in lines too. A row that has none takes the nearest one's place.
    for (std::vector<Side> &side : ends) {
        for (std::size_t r = belowLip + 1; r < rows; ++r)
            if (!side[r].isKnown && side[r - 1].isKnown)
                side[r] = {side[r - 1].across, 0, true};
        for (std::size_t r = rows - 1; r-- > belowLip;)
            if (!side[r].isKnown && side[r + 1].isKnown)
                side[r] = {side[r + 1].across, 0, true};
        for (int pass = 0; pass < SidePasses; ++pass) {
            const std::vector<Side> before = side;
            for (std::size_t r = belowLip; r < rows; ++r) {
                const Side &above = before[r > belowLip ? r - 1 : r], &below = before[std::min(r + 1, rows - 1)];
                side[r].across = 0.5f * before[r].across + 0.25f * (above.across + below.across);
                side[r].free = 0.5f * before[r].free + 0.25f * (above.free + below.free);
            }
        }
        for (std::size_t r = belowLip; r < rows; ++r)
            side[r].free = side[r].isKnown ? std::min(side[r].free, pastLip(r)) : 0;
    }
    // The same from one row to the next, so that its sides go down in a line and not in steps.
    for (int pass = 0; pass < DownPasses; ++pass) {
        const std::vector<std::array<float, 3>> before = grid;
        for (std::size_t r = belowLip; r < rows; ++r) {
            const std::size_t below = std::min(r + 1, rows - 1);
            for (std::size_t c = 0; c < across; ++c)
                grid[r * across + c][0] = 0.5f * before[r * across + c][0]
                        + 0.25f * (before[(r - 1) * across + c][0] + before[below * across + c][0]);
        }
    }

    // Over the lip the water bends down in a curve, already dropping before it, not at a crease:
    // the rows around it are evened out down the sheet. The first row stays where it is: it's the
    // edge of the river's surface.
    const std::size_t bend = std::min(rows - 1, belowLip + BrinkRows);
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
        for (std::size_t r = belowLip; r < rows; ++r) {
            const std::size_t below = std::min(r + 1, rows - 1);
            for (std::size_t c = 0; c < across; ++c) {
                const std::size_t left = c > 0 ? c - 1 : c;
                const std::size_t right = c + 1 < across ? c + 1 : c;
                grid[r * across + c][0] = 0.4f * before[r * across + c][0]
                        + 0.2f * (before[(r - 1) * across + c][0] + before[below * across + c][0])
                        + 0.1f * (before[r * across + left][0] + before[r * across + right][0]);
            }
        }
    }

    // How many metres the sheet stands clear of the rock behind it, for liquid.gdshader's white
    // water: none up to the lip. Evened out, as the rock goes out in steps from ledge to ledge.
    std::vector<float> clear(grid.size(), 0.0f);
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
    // Past the last of its water the sheet's sides go down into the rock, or they would lie on ground
    // that the fall never wets: a bank, or the hillside past the crest of a ridge.
    const auto goIn = [&](std::size_t r, std::size_t from, std::ptrdiff_t direction) {
        for (std::ptrdiff_t c = std::ptrdiff_t(from); c >= 0 && c < std::ptrdiff_t(across); c += direction) {
            const std::size_t i = (r - belowLip) * across + std::size_t(c);
            float &front = grid[r * across + std::size_t(c)][0];
            // The deeper the farther it is from there, so that they leave the ground in a line. But
            // not where water falls free: as found, as evening out the front lifts it off a hillside.
            const float deep = std::min(std::abs(columns[std::size_t(c)] - columns[from]) * GoesIn, Buried);
            const float inside = std::min(front, rockBehind[i] + FilmOnRock) - deep;
            if (found[i] <= FreeOfRock)
                front = std::lerp(inside, front, ends[direction < 0 ? 0 : 1][r].free);
        }
    };
    for (std::size_t r = belowLip; r < rows; ++r) {
        goIn(r, lastWet[0][r - belowLip], -1);
        goIn(r, lastWet[1][r - belowLip], 1);
    }
    evenOut(clear);
    // How thick the falling water is, evened out in the same way.
    const std::size_t fallRows = rows - belowLip;
    for (int pass = 0; pass < ThickPasses; ++pass) {
        const std::vector<float> before = thick;
        for (std::size_t r = 0; r < fallRows; ++r) {
            for (std::size_t c = 0; c < across; ++c) {
                const std::size_t left = c > 0 ? c - 1 : c;
                const std::size_t right = c + 1 < across ? c + 1 : c;
                const std::size_t above = r > 0 ? r - 1 : r;
                const std::size_t below = r + 1 < fallRows ? r + 1 : r;
                thick[r * across + c] = 0.2f
                        * (before[r * across + c] + before[above * across + c]
                           + before[below * across + c] + before[r * across + left]
                           + before[r * across + right]);
            }
        }
    }
    // But no farther back than just inside the rock: above the lip that would be in the river.
    for (std::size_t i = 0; i < thick.size(); ++i) {
        const float toRock = grid[belowLip * across + i][0] - rockBehind[i];
        thick[i] = std::clamp(toRock + IntoCliff, 0.0f, thick[i]);
    }

    // The sheet ends where the water does: each row's points are spread out from the one side of it to
    // the other, wherever those are at its height, or into the rock where the water reaches that. At
    // both, its back comes round to its front and is joined to it, so that it's closed all around.
    std::vector<float> inside(grid.size(), WidestSide); // metres in from the side, for its white water
    std::vector<float> lipAt(grid.size()); // the level at the lip above each point
    std::vector<float> made(grid.size()); // and that of the sheet's first row
    const float start = columns.front(), whole = columns.back() - start;
    std::vector<float> lefts(rows, start), rights(rows, columns.back());
    for (std::size_t r = belowLip; r < rows; ++r) {
        lefts[r] = std::lerp(start, ends[0][r].across, ends[0][r].free);
        rights[r] = std::lerp(columns.back(), ends[1][r].across, ends[1][r].free);
    }
    // Where the rock beside the fall ends, the film of water on it does too. It draws in towards the
    // falling water on its way down there, or its lower edge would be a level line.
    const float drawsIn = SideSlope * (top - bottom) / float(rowsDown);
    for (std::size_t r = rows - 1; r-- > belowLip;) {
        const float inwards = pastLip(r);
        lefts[r] = std::lerp(lefts[r], std::max(lefts[r], lefts[r + 1] - drawsIn), inwards);
        rights[r] = std::lerp(rights[r], std::min(rights[r], rights[r + 1] + drawsIn), inwards);
    }
    for (std::size_t r = 0; r < rows; ++r) {
        float left = lefts[r], right = rights[r];
        if (right - left < m_mapCell) {
            const float middle = (left + right) / 2;
            left = middle - m_mapCell / 2;
            right = middle + m_mapCell / 2;
        }
        // A narrow fall frays less far in.
        const float reach = std::max(std::min((right - left) * FrayedPart, WidestSide), m_mapCell);
        const std::size_t first = r * across;
        const std::vector<std::array<float, 3>> there(grid.begin() + std::ptrdiff_t(first),
                                                      grid.begin() + std::ptrdiff_t(first + across));
        const std::vector<float> clearThere(clear.begin() + std::ptrdiff_t(first),
                                            clear.begin() + std::ptrdiff_t(first + across));
        std::vector<float> thickThere;
        if (r >= belowLip)
            thickThere.assign(thick.begin() + std::ptrdiff_t(first - belowLip * across),
                              thick.begin() + std::ptrdiff_t(first - belowLip * across + across));
        for (std::size_t c = 0; c < across; ++c) {
            const std::size_t i = first + c;
            const float at = r < belowLip ? columns[c] : left + (columns[c] - start) / whole * (right - left);
            const std::size_t after = std::clamp<std::size_t>(
                    std::size_t(std::ranges::upper_bound(columns, at) - columns.begin()), 1, across - 1);
            const float part = std::clamp((at - columns[after - 1]) / (columns[after] - columns[after - 1]),
                                          0.0f, 1.0f);
            const auto between = [&](const auto &valueOf) {
                return std::lerp(float(valueOf(after - 1)), float(valueOf(after)), part);
            };
            lipAt[i] = between([&](std::size_t k) { return m_lipLevels[k]; });
            made[i] = between([&](std::size_t k) { return level[k][1]; });
            if (r < belowLip)
                continue;
            grid[i] = {between([&](std::size_t k) { return there[k][0]; }),
                       between([&](std::size_t k) { return there[k][1]; }), at};
            clear[i] = between([&](std::size_t k) { return clearThere[k]; });
            // Rounded, a place on the edge can come to lie just outside it.
            const float away = std::max(std::min(at - left, right - at), 0.0f);
            inside[i] = std::min(away / reach, 1.0f) * WidestSide;
            // Round, as a drop's edge is.
            thick[i - belowLip * across] = between([&](std::size_t k) { return thickThere[k]; })
                    * std::sqrt(1 - sq(1 - std::min(away / reach, 1.0f)));
        }
    }
    // Where a side passes from one column to the next, what was read there jumps a little from row to
    // row. Now that each column runs down the water itself, that is evened out along them.
    for (int pass = 0; pass < DownPasses; ++pass) {
        const std::vector<std::array<float, 3>> before = grid;
        for (std::size_t r = belowLip + 1; r < rows; ++r) {
            const std::size_t below = std::min(r + 1, rows - 1);
            for (std::size_t c = 0; c < across; ++c) {
                for (const std::size_t k : {0, 2}) {
                    grid[r * across + c][k] = 0.5f * before[r * across + c][k]
                            + 0.25f * (before[(r - 1) * across + c][k] + before[below * across + c][k]);
                }
            }
        }
    }

    return meshOf({std::move(grid), std::move(clear), std::move(thick), std::move(inside),
                   std::move(lipAt), std::move(made), {columns.front(), columns.back()}});
}

godot::Array FallWater::sheetOnRock(std::vector<std::array<float, 3>> grid, std::size_t firstFlowing,
                                    std::size_t lastFlowing) const
{
    const std::vector<float> &columns = m_cut.columns;
    const std::size_t across = columns.size();
    if (firstFlowing + 2 * InWater >= lastFlowing)
        return {};
    // What comes over in each column that water comes over in, between the strips.
    std::vector<LipFlow> wet;
    std::ranges::copy_if(m_flow, std::back_inserter(wet),
                         [](const LipFlow &strip) { return strip.depth > 0; });
    std::vector<LipFlow> starts;
    for (std::size_t c = firstFlowing; c <= lastFlowing; ++c) {
        const auto next = std::ranges::lower_bound(wet, columns[c], {}, &LipFlow::across);
        const LipFlow &after = next == wet.end() ? wet.back() : *next;
        const LipFlow &before = next == wet.begin() ? wet.front() : *(next - 1);
        const float apart = after.across - before.across;
        const float part = apart > 0 ? std::clamp((columns[c] - before.across) / apart, 0.0f, 1.0f) : 0;
        starts.push_back({columns[c], m_lipLevels[c], std::lerp(before.depth, after.depth, part),
                          std::lerp(before.along, after.along, part),
                          std::lerp(before.aside, after.aside, part)});
    }
    for (int pass = 0; pass < StartPasses; ++pass) {
        const std::vector<LipFlow> before = starts;
        for (std::size_t c = 0; c < starts.size(); ++c) {
            const LipFlow &left = before[c > 0 ? c - 1 : c];
            const LipFlow &right = before[std::min(c + 1, starts.size() - 1)];
            const float part = c > 0 && c + 1 < starts.size() ? partBetween(columns, firstFlowing + c) : 0.5f;
            starts[c].depth = 0.5f * before[c].depth + 0.5f * std::lerp(left.depth, right.depth, part);
            starts[c].along = 0.5f * before[c].along + 0.5f * std::lerp(left.along, right.along, part);
            starts[c].aside = 0.5f * before[c].aside + 0.5f * std::lerp(left.aside, right.aside, part);
        }
    }
    const auto groundUnder = [this](const std::array<float, 3> &place) {
        return groundHeightAt(m_kernels->ground, m_way[0] * place[0] - m_way[1] * place[2],
                              m_way[1] * place[0] + m_way[0] * place[2]);
    };
    const auto outside = [&](std::size_t c) {
        return c < firstFlowing ? columns[firstFlowing] - columns[c]
                : c > lastFlowing ? columns[c] - columns[lastFlowing] : 0.0f;
    };
    // On its way to the lip the water runs over what stands up in between, as a ledge does, with its
    // depth on it, but no higher than it comes there. Straight on to the lip it would go under that.
    const std::size_t belowLip = m_cut.rows.size();
    std::vector<std::vector<float>> lifted; // metres, by rows, for each column that water comes over in
    for (std::size_t c = firstFlowing; c <= lastFlowing; ++c) {
        const float comes = grid[c][1];
        const float deep = comes - groundUnder(grid[c]);
        std::vector<float> least, heights;
        for (std::size_t r = 0; r < belowLip; ++r) {
            const std::array<float, 3> &place = grid[r * across + c];
            const float film = std::max(std::lerp(deep, starts[c - firstFlowing].depth,
                                                  float(r) / float(belowLip - 1)), LeastOver);
            least.push_back(std::max(place[1], std::min(groundUnder(place) + film, comes)));
        }
        heights = least;
        for (int pass = 0; pass < LedgePasses; ++pass) {
            const std::vector<float> before = heights;
            for (std::size_t r = 1; r + 1 < belowLip; ++r)
                heights[r] = std::max(0.5f * before[r] + 0.25f * (before[r - 1] + before[r + 1]), least[r]);
        }
        std::vector<float> &lift = lifted.emplace_back();
        for (std::size_t r = 0; r < belowLip; ++r)
            lift.push_back(heights[r] - grid[r * across + c][1]);
        starts[c - firstFlowing].level += lift.back();
    }
    for (std::size_t r = 0; r < belowLip; ++r) {
        for (std::size_t c = 0; c < across; ++c) {
            const std::size_t from = std::clamp(c, firstFlowing, lastFlowing) - firstFlowing;
            grid[r * across + c][1] += lifted[from][r] * std::max(1 - outside(c) / SideRound, 0.0f);
        }
    }
    const std::vector<FallPath> paths =
            fallPaths(m_kernels->ground, m_way, m_cut.rows.back(), starts, m_pool - Plunge,
                      m_beyond + MostSpread);

    const std::size_t points = paths.front().points.size();
    const auto evenDown = [points](std::vector<float> &values) {
        for (int pass = 0; pass < SidePasses; ++pass) {
            const std::vector<float> before = values;
            for (std::size_t i = 0; i < points; ++i)
                values[i] = 0.5f * before[i]
                        + 0.25f * (before[i > 0 ? i - 1 : i] + before[std::min(i + 1, points - 1)]);
        }
    };
    // How far it is from the last of the water on each side to the bank beside it, and whether there is
    // one: then the water reaches that.
    std::array<std::vector<float>, 2> toBank, hasBank;
    for (std::size_t side = 0; side < 2; ++side) {
        const FallPath &path = side == 0 ? paths.front() : paths.back();
        for (const FallPath::Point &point : path.points) {
            std::array<float, 3> place = point.place;
            float beside = 0;
            while (beside < WidestToBank && groundUnder(place) < place[1]) {
                beside += m_mapCell;
                place[2] += side == 0 ? -m_mapCell : m_mapCell;
            }
            toBank[side].push_back(beside);
            hasBank[side].push_back(beside < WidestToBank ? 1.0f : 0.0f);
        }
        evenDown(toBank[side]);
        evenDown(hasBank[side]);
    }
    // How much of it has broken up at each point, by how far it has tumbled down. Not where it runs
    // over flat rock: there it's a film again.
    std::vector<std::vector<float>> broken;
    for (std::size_t p = 0; p < paths.size(); ++p) {
        const std::vector<FallPath::Point> &path = paths[p].points;
        std::vector<float> &values = broken.emplace_back();
        float from = starts[p].level; // what it tumbles down from: the lip, or where it last landed
        for (std::size_t i = 0; i < points; ++i) {
            const float down = path[i > 0 ? i - 1 : i].place[1] - path[std::min(i + 1, points - 1)].place[1];
            const float steep = std::clamp((down / (2 * FallPath::Spacing) - FlatRock) / FlatRock, 0.0f, 1.0f);
            if (steep <= 0)
                from = path[i].place[1];
            const float fallen = from - path[i].place[1];
            const float tumbled = std::clamp((fallen - TumblesFrom) / (TumblesTo - TumblesFrom), 0.0f, 1.0f);
            values.push_back(path[i].runs || i == 0 ? std::max(path[i].clear, WholeWhite * tumbled) * steep
                                                    : values.back());
        }
        evenDown(values);
    }
    std::vector<float> clear(grid.size(), 0.0f), thick;
    // The point at the lip itself is the last row's before it.
    for (std::size_t i = 1; i < points; ++i) {
        const float pastLip = std::min(float(i) / float(BrinkRows), 1.0f);
        for (std::size_t c = 0; c < across; ++c) {
            const std::size_t from = std::clamp(c, firstFlowing, lastFlowing) - firstFlowing;
            const FallPath::Point &point = paths[from].points[i];
            const LipFlow &start = starts[from];
            std::array<float, 3> place = point.place;
            const float fallen = std::max(start.level - place[1], 0.0f);
            const float fast = std::sqrt(sq(start.along) + 2 * Gravity * fallen);
            float deep = std::max(start.depth * start.along / std::max(fast, 0.1f), LeastThick);
            deep = std::min(deep, point.clear + IntoCliff);
            if (const float beside = outside(c); beside > 0) {
                // Past the last of the water the sheet goes on into the bank beside it, or where there is
                // none, curves back into the rock behind it.
                const std::size_t side = c < firstFlowing ? 0 : 1;
                const float whole = outside(c < firstFlowing ? 0 : across - 1);
                // Round, as water has no corners.
                const float turned = beside / whole * std::numbers::pi_v<float> / 2;
                const float into = (point.clear + Buried) * (1 - std::cos(turned));
                const float aside = SideRound * std::sin(turned);
                std::array<float, 3> level = place;
                level[2] = place[2] + (c < firstFlowing ? -beside : beside);
                std::array<float, 3> bank = place;
                const float reaches = (toBank[side][i] + IntoBank) * beside / whole;
                bank[2] += side == 0 ? -reaches : reaches;
                place[2] += side == 0 ? -aside : aside;
                for (std::size_t axis = 0; axis < 3; ++axis) {
                    const float round = place[axis] + point.toRock[axis] * into;
                    place[axis] = std::lerp(level[axis], std::lerp(round, bank[axis], hasBank[side][i]), pastLip);
                }
                deep *= 1 - beside / whole;
            }
            grid.push_back(place);
            clear.push_back(broken[from][i]);
            thick.push_back(deep);
        }
    }
    std::vector<float> inside, lipAt, made;
    for (std::size_t i = 0; i < grid.size(); ++i) {
        const std::size_t c = i % across;
        // Its clumps end with the water, or they would stand out of the bank.
        inside.push_back(std::clamp(std::min(columns[c] - columns[firstFlowing],
                                             columns[lastFlowing] - columns[c]), 0.0f, WidestSide));
        lipAt.push_back(m_lipLevels[c]);
        // Its sides go up and down with the last of the water, as there is none beside that.
        made.push_back(grid[std::clamp(c, firstFlowing + InWater, lastFlowing - InWater)][1]);
    }
    const std::array<float, 2> water{columns[firstFlowing + InWater], columns[lastFlowing - InWater]};
    return meshOf({std::move(grid), std::move(clear), std::move(thick), std::move(inside),
                   std::move(lipAt), std::move(made), water, true});
}

godot::Array FallWater::meshOf(const Sheet &sheet) const
{
    const auto &[grid, clear, thick, inside, lipAt, made, water, followsWater] = sheet;
    const std::vector<float> &columns = m_cut.columns;
    const std::size_t across = columns.size();
    const std::size_t belowLip = m_cut.rows.size();
    const std::size_t rows = grid.size() / across;
    const std::size_t fallRows = rows - belowLip;
    // Where each point is in metres along the water's surface, for liquid.gdshader to lay its pattern
    // at the same size on every side: around it, from the middle of its row, and down it, the same
    // for all of a row. At the first row both are the place across the map, as on the river there.
    std::vector<float> down(rows, m_cut.rows.front());
    for (std::size_t r = 1; r < rows; ++r) {
        float metres = 0;
        const std::size_t first = across / 4, last = across - across / 4; // the front, without its sides
        for (std::size_t c = first; c < last; ++c) {
            const auto &above = grid[(r - 1) * across + c], &here = grid[r * across + c];
            metres += std::hypot(here[0] - above[0], here[1] - above[1]);
        }
        down[r] = down[r - 1]
                + (followsWater && r >= belowLip ? FallPath::Spacing : metres / float(last - first));
    }
    std::vector<float> around(grid.size());
    for (std::size_t r = 0; r < rows; ++r) {
        const std::size_t middle = across / 2;
        const auto stepTo = [&](std::size_t c, std::size_t next) {
            // Each column is the way that its water takes, which carries the pattern along.
            // Not beside it, from there into the bank.
            const float from = std::min(columns[c], columns[next]), to = std::max(columns[c], columns[next]);
            if (followsWater && from >= water[0] && to <= water[1])
                return to - from;
            const auto &here = grid[r * across + c], &there = grid[r * across + next];
            return std::hypot(there[2] - here[2], r < belowLip ? 0 : there[0] - here[0]);
        };
        around[r * across + middle] = -grid[r * across + middle][2];
        for (std::size_t c = middle; c + 1 < across; ++c)
            around[r * across + c + 1] = around[r * across + c] - stepTo(c, c + 1);
        for (std::size_t c = middle; c > 0; --c)
            around[r * across + c - 1] = around[r * across + c] + stepTo(c, c - 1);
    }
    // Evened out down the fall, or the pattern would lean one way and the other from row to row.
    for (int pass = 0; pass < AroundPasses; ++pass) {
        const std::vector<float> before = around;
        for (std::size_t i = belowLip * across; i < around.size(); ++i) {
            const std::size_t below = i + across < around.size() ? i + across : i;
            around[i] = 0.5f * before[i] + 0.25f * (before[i - across] + before[below]);
        }
    }

    // In Godot's world; each corner's normal from its neighbours, facing up and out.
    const auto place = [this](const std::array<float, 3> &point) {
        const auto &[along, height, side] = point;
        return godot::Vector3(m_way[0] * along - m_way[1] * side, height,
                              -(m_way[1] * along + m_way[0] * side));
    };
    const godot::Vector3 out(m_way[0], 0, -m_way[1]);
    // The water is a volume: below the lip it has a front and a back, which meet at its sides. One
    // vertex for each point of the grid, written straight into the arrays; then one for each point
    // of the back. Where the water runs down the rock, its back lies inside that.
    const std::size_t backs = rows * across; // the first vertex of the back
    const auto count = std::int64_t(backs + fallRows * across);
    godot::PackedVector3Array positions, normals;
    godot::PackedColorArray colours;
    godot::PackedVector2Array uvs, kinds;
    godot::PackedFloat32Array custom, rivers, places;
    godot::PackedInt32Array indices;
    places.resize(count * 2);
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
    float *place_on = places.ptrw();
    // As much higher or lower as the river's water stands now where the sheet begins, and less and
    // less as it falls. Not by its picture nearer to the lip: the drop has pulled it down there.
    // Never quite 0, or liquid.gdshader wouldn't look up the foam that the river brings.
    const auto onRiver = [&](std::size_t r, std::size_t c) {
        const std::size_t i = r * across + c;
        const float fallen = std::max(lipAt[i] - grid[i][1], 0.0f);
        const float along = m_cut.rows.front();
        const float side = std::clamp(followsWater ? columns[c] : grid[i][2], water[0], water[1]);
        // Where it follows the water's own paths, the lip has the water's own level already.
        const float counts = followsWater ? 1 - float(r) / float(belowLip - 1)
                : r < belowLip ? 1.0f : 1 - fallen / RiverEnds;
        return m_rivers.cornerOf(
                {m_way[0] * along - m_way[1] * side, m_way[1] * along + m_way[0] * side, made[i], 0,
                 m_grid, std::clamp(counts, 0.001f, 1.0f)});
    };
    for (std::size_t i = 0; i < grid.size(); ++i)
        position[i] = place(grid[i]);
    for (std::size_t i = 0; i < thick.size(); ++i) {
        const auto &[along, height, side] = grid[belowLip * across + i];
        position[backs + i] = place({along - thick[i], height, side});
    }
    // From its neighbours in the rows from the first on, of which there are so many.
    const auto facingOf = [&](std::size_t first, std::size_t many, std::size_t r, std::size_t c) {
        const godot::Vector3 *at = position + first;
        const godot::Vector3 side = at[r * across + std::min(c + 1, across - 1)]
                - at[r * across + (c > 0 ? c - 1 : 0)];
        const godot::Vector3 down = at[std::min(r + 1, many - 1) * across + c]
                - at[(r > 0 ? r - 1 : 0) * across + c];
        const godot::Vector3 facing = side.cross(down).normalized();
        return facing.y + facing.dot(out) < 0 ? -facing : facing;
    };
    for (std::size_t r = 0; r < rows; ++r) {
        for (std::size_t c = 0; c < across; ++c) {
            const std::size_t i = r * across + c;
            normal[i] = facingOf(0, rows, r, c);
            colour[i] = m_vertexLook.colour;
            // How far it has fallen below the river's level, for liquid.gdshader to lay its
            // pattern down the face as it does along the river.
            uv[i] = {0, r < belowLip ? 0.0f : std::max(lipAt[i] - grid[i][1], 0.0f)};
            kind[i] = m_vertexLook.kind;
            flow[i * 4] = m_way[0];
            flow[i * 4 + 1] = -m_way[1];
            flow[i * 4 + 2] = clear[i];
            flow[i * 4 + 3] = inside[i];
            place_on[i * 2] = around[i];
            place_on[i * 2 + 1] = down[r];
            std::ranges::copy(onRiver(r, c), river + i * 4);
        }
    }
    // Where the river's surface has vertices, those are the sheet's too.
    for (std::size_t i = 0; i < m_edge.size(); ++i) {
        if (!m_edge[i])
            continue;
        position[i] = m_edge[i]->place;
        if (i < across)
            normal[i] = {0, 1, 0};
        std::ranges::copy(m_edge[i]->river, river + i * 4);
    }
    // What the front has, the back has too, but for the way it faces.
    for (std::size_t r = 0; r < fallRows; ++r) {
        for (std::size_t c = 0; c < across; ++c) {
            const std::size_t from = (belowLip + r) * across + c;
            const std::size_t i = backs + r * across + c;
            normal[i] = -facingOf(backs, fallRows, r, c);
            colour[i] = colour[from];
            uv[i] = uv[from];
            kind[i] = kind[from];
            std::copy_n(place_on + from * 2, 2, place_on + i * 2);
            std::copy_n(flow + from * 4, 4, flow + i * 4);
            std::copy_n(river + from * 4, 4, river + i * 4);
        }
    }
    // Two triangles for each square of it, turned to face the way its corners' normals do:
    // Godot's front faces wind clockwise seen from in front.
    // The back comes first, so that it shows through the gaps in the front.
    const std::size_t backSquares = (fallRows - 1) * (across - 1);
    indices.resize(std::int64_t(((rows - 1) * (across - 1) + backSquares) * 6));
    std::int32_t *index = indices.ptrw();
    const auto addSquare = [&](std::size_t first, std::size_t below, std::size_t beside) {
        const auto a = std::int32_t(first), b = std::int32_t(first + below),
                   d = std::int32_t(first + beside), e = std::int32_t(first + below + beside);
        // Water that divides around a rock parts there.
        if (followsWater && first >= belowLip * across
            && std::max(position[a].distance_to(position[d]), position[b].distance_to(position[e])) > Parts)
            return;
        const bool flip = (position[b] - position[a]).cross(position[d] - position[a])
                                  .dot(normal[a]) > 0;
        for (const std::int32_t corner :
             {a, flip ? d : b, flip ? b : d, d, flip ? e : b, flip ? b : e})
            *index++ = corner;
    };
    for (std::size_t r = 0; r + 1 < fallRows; ++r) {
        for (std::size_t c = 0; c + 1 < across; ++c) {
            addSquare(backs + r * across + c, across, 1);
        }
    }
    for (std::size_t r = 0; r + 1 < rows; ++r) {
        for (std::size_t c = 0; c + 1 < across; ++c) {
            addSquare(r * across + c, across, 1);
        }
    }
    indices.resize(index - indices.ptr());
    godot::Array arrays;
    arrays.resize(godot::Mesh::ARRAY_MAX);
    arrays[godot::Mesh::ARRAY_VERTEX] = positions;
    arrays[godot::Mesh::ARRAY_NORMAL] = normals;
    arrays[godot::Mesh::ARRAY_TEX_UV] = uvs;
    arrays[godot::Mesh::ARRAY_TEX_UV2] = kinds;
    arrays[godot::Mesh::ARRAY_COLOR] = colours;
    arrays[godot::Mesh::ARRAY_CUSTOM0] = custom;
    arrays[godot::Mesh::ARRAY_CUSTOM1] = rivers;
    arrays[godot::Mesh::ARRAY_CUSTOM2] = places;
    arrays[godot::Mesh::ARRAY_INDEX] = indices;
    return arrays;
}

void FallWater::showSheet(const godot::Array &arrays)
{
    if (arrays.is_empty())
        return;
    godot::Ref<godot::ArrayMesh> mesh;
    mesh.instantiate();
    mesh->add_surface_from_arrays(godot::Mesh::PRIMITIVE_TRIANGLES, arrays, {}, {},
                                  std::uint64_t(godot::Mesh::ARRAY_CUSTOM_RGBA_FLOAT)
                                                  << godot::Mesh::ARRAY_FORMAT_CUSTOM0_SHIFT
                                          | std::uint64_t(godot::Mesh::ARRAY_CUSTOM_RGBA_FLOAT)
                                                  << godot::Mesh::ARRAY_FORMAT_CUSTOM1_SHIFT
                                          | std::uint64_t(godot::Mesh::ARRAY_CUSTOM_RG_FLOAT)
                                                  << godot::Mesh::ARRAY_FORMAT_CUSTOM2_SHIFT);
    m_sheetNode->set_mesh(mesh);
}

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#include "fluid_surface_effect.h"

#include "godot_colour.h"

#include <godot_cpp/classes/file_access.hpp>

#include <godot_cpp/classes/rd_sampler_state.hpp>
#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_texture_format.hpp>
#include <godot_cpp/classes/rd_texture_view.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/render_scene_buffers_rd.hpp>
#include <godot_cpp/classes/render_scene_data.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/uniform_set_cache_rd.hpp>
#include <godot_cpp/variant/projection.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <cmath>
#include <cstring>

namespace neweden {

namespace {

using RD = godot::RenderingDevice;

constexpr std::uint32_t GroupSize = 64; // as in the kernels
constexpr float ParticleRadius = 0.5f; // metres, so that neighbours overlap into one surface
constexpr float MostPixels = 24; // across a particle, so that one up close costs no more
// Of the water's density, where its surface is (Lague's densityOffset; the simulation's rest
// density is 630).
constexpr float WaterLevel = 200;
// Metres around the water's grid that its mist drifts to at the most, to the sides and up
// (FallWaterMist's speeds, over the longest that it lasts).
constexpr float DriftsAside = 19;
constexpr float DriftsUp = 8;

enum Kernel { Clear, Cover, Splat, March, Mist, Kernels };

// The kernels' files, each compiled after Common; edited while the client runs, they're reloaded.
const char *const ShaderFolder = "res://fluid_surface/";
const char *const Common = "common.comp";
const char *const Files[Kernels] = {"clear.comp", "cover.comp", "splat.comp", "march.comp",
                                    "mist.comp"};
constexpr std::uint32_t WatchEvery = 30; // frames between looks at the files

enum Image { Behind, MistAmount, Coverage, Images };

// As the kernels' Camera block lays it out.
struct Camera
{
    float view[16];
    float projection[16];
    float inverseProjection[16];
    float size[2];
    float radius;
    float mostPixels;
    float sky[3];
    float floor;
    float inverseView[16];
    float corner[3];
    float cell;
    float waterSize[3];
    float level;
    float water[3];
    float clear;
    float way[2];
    float speed;
    float time;
    float sun[4]; // the way towards it, in Godot's world
    float sunLight[4];
};

struct Settings
{
    std::uint32_t count;
    std::uint32_t drawsSurface;
    std::uint32_t unused[2];
    std::uint32_t first[2];
    std::uint32_t covers[2];
};

void copyMatrix(const godot::Projection &matrix, float *to)
{
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row)
            *to++ = float(matrix[column][row]);
    }
}

std::uint32_t groupsFor(std::uint64_t threads)
{
    return std::uint32_t((threads + GroupSize - 1) / GroupSize);
}

// The pixels that a box in Godot's world can cover, or all of them where it reaches behind the
// camera. Empty if it's out of view.
godot::Rect2i pixelsOf(const godot::AABB &box, const godot::Projection &toScreen, godot::Vector2i size)
{
    const godot::Rect2i screen({0, 0}, size);
    godot::Vector2 least(INFINITY, INFINITY);
    godot::Vector2 most = -least;
    for (int corner = 0; corner < 8; ++corner) {
        const godot::Vector3 at = box.get_endpoint(corner);
        const godot::Vector4 clip = toScreen.xform(godot::Vector4(at.x, at.y, at.z, 1));
        if (clip.w < 0.1f)
            return screen;
        const godot::Vector2 pixel = (godot::Vector2(clip.x, clip.y) / clip.w * 0.5f
                                      + godot::Vector2(0.5f, 0.5f)) * godot::Vector2(size);
        least = least.min(pixel);
        most = most.max(pixel);
    }
    const godot::Vector2 end(size);
    const godot::Vector2i from(least.clamp({}, end).floor());
    return {from, godot::Vector2i(most.clamp({}, end).ceil()) - from};
}

} // namespace

FluidSurfaceEffect::FluidSurfaceEffect()
{
    set_effect_callback_type(EFFECT_CALLBACK_TYPE_POST_TRANSPARENT);
    setSky({0.55f, 0.65f, 0.8f}, 1);
}

FluidSurfaceEffect::~FluidSurfaceEffect()
{
    if (!m_device)
        return;
    freeImages();
    for (const godot::RID &shader : m_shaders) {
        if (shader.is_valid())
            m_device->free_rid(shader);
    }
    for (const godot::RID &rid : {m_camera, m_sampler, m_linear, m_repeating}) {
        if (rid.is_valid())
            m_device->free_rid(rid);
    }
}

void FluidSurfaceEffect::showParticles(const godot::RID &positions, std::uint32_t count)
{
    m_positions = positions;
    m_count = positions.is_valid() ? count : 0;
}

void FluidSurfaceEffect::setWater(const godot::Color &colour, float clear, float light)
{
    const godot::Color working = workingColour(colour).srgb_to_linear();
    m_waterColour[0] = working.r * light;
    m_waterColour[1] = working.g * light;
    m_waterColour[2] = working.b * light;
    m_clear = clear;
}

void FluidSurfaceEffect::setFlow(std::array<float, 2> way, float speed,
                                 const godot::Ref<godot::Texture2D> &ripples,
                                 const godot::Ref<godot::Texture2D> &noise)
{
    m_way = way;
    m_speed = speed;
    m_ripples = ripples;
    m_noise = noise;
}

void FluidSurfaceEffect::showWater(const godot::RID &water, std::array<float, 3> corner, float cell,
                                   std::array<float, 3> size, float floor)
{
    m_water = water;
    m_corner = corner;
    m_cell = cell;
    m_waterSize = size;
    m_floor = floor;
}

void FluidSurfaceEffect::setSun(std::array<float, 3> towards, const godot::Color &colour,
                                float energy)
{
    const godot::Color working = workingColour(colour).srgb_to_linear();
    for (std::size_t i = 0; i < 3; ++i)
        m_sun[i] = towards[i];
    m_sunLight[0] = working.r * energy;
    m_sunLight[1] = working.g * energy;
    m_sunLight[2] = working.b * energy;
}

void FluidSurfaceEffect::setSky(const godot::Color &sky, float light)
{
    const godot::Color working = workingColour(sky).srgb_to_linear();
    m_sky[0] = working.r * light;
    m_sky[1] = working.g * light;
    m_sky[2] = working.b * light;
}

std::uint64_t FluidSurfaceEffect::shaderTimes()
{
    std::uint64_t times = godot::FileAccess::get_modified_time(godot::String(ShaderFolder) + Common);
    for (const char *file : Files)
        times += godot::FileAccess::get_modified_time(godot::String(ShaderFolder) + file);
    return times;
}

bool FluidSurfaceEffect::compileShaders()
{
    const godot::String common =
            godot::FileAccess::get_file_as_string(godot::String(ShaderFolder) + Common);
    std::array<godot::RID, Kernels> shaders{};
    std::array<godot::RID, Kernels> pipelines{};
    const auto drop = [&] {
        for (const godot::RID &shader : shaders) {
            if (shader.is_valid())
                m_device->free_rid(shader);
        }
    };
    for (int kernel = 0; kernel < Kernels; ++kernel) {
        const godot::String path = godot::String(ShaderFolder) + Files[kernel];
        godot::Ref<godot::RDShaderSource> source;
        source.instantiate();
        source->set_language(RD::SHADER_LANGUAGE_GLSL);
        source->set_stage_source(RD::SHADER_STAGE_COMPUTE,
                                 common + godot::FileAccess::get_file_as_string(path));
        const godot::Ref<godot::RDShaderSPIRV> code = m_device->shader_compile_spirv_from_source(source);
        const godot::String error = code.is_valid()
                ? code->get_stage_compile_error(RD::SHADER_STAGE_COMPUTE)
                : godot::String("no result");
        if (!error.is_empty()) {
            godot::UtilityFunctions::push_error(path, " doesn't compile: ", error);
            drop();
            return false;
        }
        shaders[std::size_t(kernel)] = m_device->shader_create_from_spirv(code);
        pipelines[std::size_t(kernel)] = m_device->compute_pipeline_create(shaders[std::size_t(kernel)]);
        if (!pipelines[std::size_t(kernel)].is_valid()) {
            godot::UtilityFunctions::push_error(path, " can't be set up");
            drop();
            return false;
        }
    }
    // The old pipelines go with their shaders.
    for (const godot::RID &shader : m_shaders) {
        if (shader.is_valid())
            m_device->free_rid(shader);
    }
    m_shaders = shaders;
    m_pipelines = pipelines;
    return true;
}

bool FluidSurfaceEffect::prepare()
{
    m_device = godot::RenderingServer::get_singleton()->get_rendering_device();
    if (!m_device) {
        godot::UtilityFunctions::push_error("Simulated water needs the Forward+ or Mobile renderer");
        return false;
    }
    m_shaderTimes = shaderTimes();
    if (!compileShaders())
        return false;
    m_camera = m_device->uniform_buffer_create(sizeof(Camera));
    godot::Ref<godot::RDSamplerState> state;
    state.instantiate();
    m_sampler = m_device->sampler_create(state); // nearest, which the depth needs
    godot::Ref<godot::RDSamplerState> linear;
    linear.instantiate();
    linear->set_min_filter(RD::SAMPLER_FILTER_LINEAR);
    linear->set_mag_filter(RD::SAMPLER_FILTER_LINEAR);
    m_linear = m_device->sampler_create(linear); // clamped, so that nothing wraps round the box
    godot::Ref<godot::RDSamplerState> repeating;
    repeating.instantiate();
    repeating->set_min_filter(RD::SAMPLER_FILTER_LINEAR);
    repeating->set_mag_filter(RD::SAMPLER_FILTER_LINEAR);
    repeating->set_mip_filter(RD::SAMPLER_FILTER_LINEAR);
    repeating->set_repeat_u(RD::SAMPLER_REPEAT_MODE_REPEAT);
    repeating->set_repeat_v(RD::SAMPLER_REPEAT_MODE_REPEAT);
    m_repeating = m_device->sampler_create(repeating); // for the liquids' ripples and noise
    return m_camera.is_valid() && m_sampler.is_valid() && m_linear.is_valid()
            && m_repeating.is_valid();
}

void FluidSurfaceEffect::freeImages()
{
    for (godot::RID &image : m_images) {
        if (image.is_valid())
            m_device->free_rid(image);
        image = {};
    }
}

void FluidSurfaceEffect::makeImages(godot::Vector2i size)
{
    freeImages();
    m_size = size;
    const RD::DataFormat formats[Images] = {RD::DATA_FORMAT_R16G16B16A16_SFLOAT,
                                            RD::DATA_FORMAT_R32_UINT, RD::DATA_FORMAT_R32_UINT};
    for (int image = 0; image < Images; ++image) {
        godot::Ref<godot::RDTextureFormat> format;
        format.instantiate();
        format->set_format(formats[image]);
        format->set_width(std::uint32_t(size.x));
        format->set_height(std::uint32_t(size.y));
        format->set_usage_bits(RD::TEXTURE_USAGE_STORAGE_BIT | RD::TEXTURE_USAGE_SAMPLING_BIT);
        godot::Ref<godot::RDTextureView> view;
        view.instantiate();
        m_images[std::size_t(image)] = m_device->texture_create(format, view);
    }
}

void FluidSurfaceEffect::_render_callback(int32_t type, godot::RenderData *data)
{
    const std::uint32_t count = m_count;
    if (type != EFFECT_CALLBACK_TYPE_POST_TRANSPARENT || m_failed || count == 0 || !data)
        return;
    if (!m_pipelines[0].is_valid() && !prepare()) {
        m_failed = true;
        return;
    }
    // Edited shaders take over as soon as they compile; until then the last ones stay.
    if (++m_sinceWatched >= WatchEvery) {
        m_sinceWatched = 0;
        const std::uint64_t times = shaderTimes();
        if (times != m_shaderTimes) {
            m_shaderTimes = times;
            if (compileShaders())
                godot::UtilityFunctions::print("Reloaded the water's shaders");
        }
    }
    auto *buffers = godot::Object::cast_to<godot::RenderSceneBuffersRD>(
            data->get_render_scene_buffers().ptr());
    godot::RenderSceneData *scene = data->get_render_scene_data();
    if (!buffers || !scene)
        return;
    const godot::Vector2i size = buffers->get_internal_size();
    if (size.x <= 0 || size.y <= 0)
        return;
    if (size != m_size)
        makeImages(size);

    // The main camera's projection, which already maps to the depth buffer and the screen's rows.
    const godot::Projection projection = scene->get_view_projection(0);
    const godot::Projection view(scene->get_cam_transform().affine_inverse());
    // The game's z is Godot's the other way round.
    const godot::AABB reaches(
            {m_corner[0] - DriftsAside, m_corner[1], -(m_corner[2] + m_waterSize[2]) - DriftsAside},
            {m_waterSize[0] + 2 * DriftsAside, m_waterSize[1] + DriftsUp, m_waterSize[2] + 2 * DriftsAside});
    const godot::Rect2i part = pixelsOf(reaches, projection * view, size);
    if (!part.has_area())
        return;
    Camera camera{};
    copyMatrix(view, camera.view);
    copyMatrix(projection, camera.projection);
    copyMatrix(projection.inverse(), camera.inverseProjection);
    camera.size[0] = float(size.x);
    camera.size[1] = float(size.y);
    camera.radius = ParticleRadius;
    camera.mostPixels = MostPixels;
    for (std::size_t i = 0; i < 3; ++i) {
        camera.sky[i] = m_sky[i];
        camera.corner[i] = m_corner[i];
        camera.waterSize[i] = m_waterSize[i];
    }
    camera.cell = m_cell;
    camera.floor = m_floor;
    camera.level = WaterLevel;
    for (std::size_t i = 0; i < 3; ++i)
        camera.water[i] = m_waterColour[i];
    camera.clear = m_clear;
    camera.way[0] = m_way[0];
    camera.way[1] = m_way[1];
    camera.speed = m_speed;
    camera.time = float(double(godot::Time::get_singleton()->get_ticks_usec()) / 1e6);
    for (std::size_t i = 0; i < 3; ++i) {
        camera.sun[i] = m_sun[i];
        camera.sunLight[i] = m_sunLight[i];
    }
    copyMatrix(godot::Projection(scene->get_cam_transform()), camera.inverseView);
    godot::PackedByteArray cameraBytes;
    cameraBytes.resize(sizeof(Camera));
    std::memcpy(cameraBytes.ptrw(), &camera, sizeof(Camera));
    m_device->buffer_update(m_camera, 0, sizeof(Camera), cameraBytes);

    const auto uniform = [](RD::UniformType kind, int binding, std::initializer_list<godot::RID> ids) {
        godot::Ref<godot::RDUniform> result;
        result.instantiate();
        result->set_uniform_type(kind);
        result->set_binding(binding);
        for (const godot::RID &id : ids)
            result->add_id(id);
        return result;
    };
    godot::TypedArray<godot::Ref<godot::RDUniform>> uniforms;
    uniforms.push_back(uniform(RD::UNIFORM_TYPE_UNIFORM_BUFFER, 0, {m_camera}));
    uniforms.push_back(uniform(RD::UNIFORM_TYPE_STORAGE_BUFFER, 1, {m_positions}));
    uniforms.push_back(uniform(RD::UNIFORM_TYPE_IMAGE, 6, {buffers->get_color_layer(0)}));
    uniforms.push_back(uniform(RD::UNIFORM_TYPE_IMAGE, 7, {m_images[Behind]}));
    uniforms.push_back(uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 8,
                               {m_sampler, buffers->get_depth_layer(0)}));
    uniforms.push_back(uniform(RD::UNIFORM_TYPE_IMAGE, 9, {m_images[Coverage]}));
    uniforms.push_back(uniform(RD::UNIFORM_TYPE_IMAGE, 10, {m_images[MistAmount]}));
    // Every pass declares the grid, so without it nothing is drawn.
    if (!m_water.is_valid())
        return;
    uniforms.push_back(uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 11, {m_linear, m_water}));
    auto *server = godot::RenderingServer::get_singleton();
    for (const auto &[binding, texture] : {std::pair{12, &m_ripples}, std::pair{13, &m_noise}}) {
        const godot::RID rid = texture->is_valid()
                ? server->texture_get_rd_texture((*texture)->get_rid())
                : godot::RID();
        if (!rid.is_valid())
            return; // not ready yet
        uniforms.push_back(uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, binding, {m_repeating, rid}));
    }

    const Settings settings{count,
                            m_drawsSurface ? 1u : 0u,
                            {0, 0},
                            {std::uint32_t(part.position.x), std::uint32_t(part.position.y)},
                            {std::uint32_t(part.size.x), std::uint32_t(part.size.y)}};
    godot::PackedByteArray constants;
    constants.resize(sizeof(Settings));
    const std::uint32_t pixelGroups = groupsFor(std::uint64_t(part.size.x) * std::uint64_t(part.size.y));
    const std::int64_t list = m_device->compute_list_begin();
    const auto run = [&](Kernel kernel, std::uint32_t groups) {
        const godot::RID set =
                godot::UniformSetCacheRD::get_cache(m_shaders[std::size_t(kernel)], 0, uniforms);
        std::memcpy(constants.ptrw(), &settings, sizeof(Settings));
        m_device->compute_list_bind_compute_pipeline(list, m_pipelines[std::size_t(kernel)]);
        m_device->compute_list_bind_uniform_set(list, set, 0);
        m_device->compute_list_set_push_constant(list, constants, sizeof(Settings));
        m_device->compute_list_dispatch(list, groups, 1, 1);
        m_device->compute_list_add_barrier(list);
    };
    run(Clear, pixelGroups);
    run(Cover, groupsFor(count));
    run(Splat, groupsFor(count));
    if (settings.drawsSurface)
        run(March, pixelGroups);
    run(Mist, pixelGroups);
    m_device->compute_list_end();
}

} // namespace neweden

// SPDX-License-Identifier: GPL-3.0-only
#include "fluid_surface_effect.h"

#include "fluid_surface_kernels.h"
#include "godot_colour.h"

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
#include <godot_cpp/classes/uniform_set_cache_rd.hpp>
#include <godot_cpp/variant/projection.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <cstring>

namespace neweden {

namespace {

using RD = godot::RenderingDevice;

constexpr std::uint32_t GroupSize = 64; // as in the kernels
constexpr float ParticleRadius = 0.5f; // metres, so that neighbours overlap into one surface
constexpr float MostPixels = 24; // across a particle, so that one up close costs no more
constexpr float Blur = 0.6f; // metres

enum Kernel { Clear, Cover, Splat, Smooth, Shade, Mist, Kernels };

const char *const Sources[Kernels] = {FluidSurfaceClear, FluidSurfaceCover, FluidSurfaceSplat,
                                      FluidSurfaceSmooth, FluidSurfaceShade, FluidSurfaceMist};

enum Image { Nearest, Thickness, SmoothA, SmoothB, Behind, MistAmount, Coverage, Images };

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
    float blur;
};

struct Settings
{
    std::uint32_t count;
    std::uint32_t across;
    std::uint32_t unused[2];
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
    for (const godot::RID &rid : {m_camera, m_sampler}) {
        if (rid.is_valid())
            m_device->free_rid(rid);
    }
}

void FluidSurfaceEffect::showParticles(const godot::RID &positions, std::uint32_t count)
{
    m_positions = positions;
    m_count = positions.is_valid() ? count : 0;
}

void FluidSurfaceEffect::setSky(const godot::Color &sky, float light)
{
    const godot::Color working = workingColour(sky).srgb_to_linear();
    m_sky[0] = working.r * light;
    m_sky[1] = working.g * light;
    m_sky[2] = working.b * light;
}

bool FluidSurfaceEffect::prepare()
{
    m_device = godot::RenderingServer::get_singleton()->get_rendering_device();
    if (!m_device) {
        godot::UtilityFunctions::push_error("Simulated water needs the Forward+ or Mobile renderer");
        return false;
    }
    for (int kernel = 0; kernel < Kernels; ++kernel) {
        godot::Ref<godot::RDShaderSource> source;
        source.instantiate();
        source->set_language(RD::SHADER_LANGUAGE_GLSL);
        source->set_stage_source(RD::SHADER_STAGE_COMPUTE,
                                 godot::String(FluidSurfaceCommon) + Sources[kernel]);
        const godot::Ref<godot::RDShaderSPIRV> code = m_device->shader_compile_spirv_from_source(source);
        const godot::String error = code.is_valid()
                ? code->get_stage_compile_error(RD::SHADER_STAGE_COMPUTE)
                : godot::String("no result");
        if (!error.is_empty()) {
            godot::UtilityFunctions::push_error("The water surface doesn't compile: ", error);
            return false;
        }
        m_shaders[std::size_t(kernel)] = m_device->shader_create_from_spirv(code);
        m_pipelines[std::size_t(kernel)] =
                m_device->compute_pipeline_create(m_shaders[std::size_t(kernel)]);
        if (!m_pipelines[std::size_t(kernel)].is_valid()) {
            godot::UtilityFunctions::push_error("The water surface can't be set up");
            return false;
        }
    }
    m_camera = m_device->uniform_buffer_create(sizeof(Camera));
    godot::Ref<godot::RDSamplerState> state;
    state.instantiate();
    m_sampler = m_device->sampler_create(state); // nearest, which the depth needs
    return m_camera.is_valid() && m_sampler.is_valid();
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
    const RD::DataFormat formats[Images] = {RD::DATA_FORMAT_R32_UINT, RD::DATA_FORMAT_R32_UINT,
                                            RD::DATA_FORMAT_R32_SFLOAT, RD::DATA_FORMAT_R32_SFLOAT,
                                            RD::DATA_FORMAT_R16G16B16A16_SFLOAT,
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
    Camera camera{};
    copyMatrix(godot::Projection(scene->get_cam_transform().affine_inverse()), camera.view);
    copyMatrix(projection, camera.projection);
    copyMatrix(projection.inverse(), camera.inverseProjection);
    camera.size[0] = float(size.x);
    camera.size[1] = float(size.y);
    camera.radius = ParticleRadius;
    camera.mostPixels = MostPixels;
    for (std::size_t i = 0; i < 3; ++i)
        camera.sky[i] = m_sky[i];
    camera.blur = Blur;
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
    for (int image = 0; image < Behind; ++image)
        uniforms.push_back(uniform(RD::UNIFORM_TYPE_IMAGE, 2 + image, {m_images[std::size_t(image)]}));
    uniforms.push_back(uniform(RD::UNIFORM_TYPE_IMAGE, 6, {buffers->get_color_layer(0)}));
    uniforms.push_back(uniform(RD::UNIFORM_TYPE_IMAGE, 7, {m_images[Behind]}));
    uniforms.push_back(uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 8,
                               {m_sampler, buffers->get_depth_layer(0)}));
    uniforms.push_back(uniform(RD::UNIFORM_TYPE_IMAGE, 9, {m_images[Coverage]}));
    uniforms.push_back(uniform(RD::UNIFORM_TYPE_IMAGE, 10, {m_images[MistAmount]}));

    Settings settings{count, 0, {0, 0}};
    godot::PackedByteArray constants;
    constants.resize(sizeof(Settings));
    const std::uint32_t pixelGroups = groupsFor(std::uint64_t(size.x) * std::uint64_t(size.y));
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
    settings.across = 1;
    run(Smooth, pixelGroups);
    settings.across = 0;
    run(Smooth, pixelGroups);
    run(Shade, pixelGroups);
    run(Mist, pixelGroups);
    m_device->compute_list_end();
}

} // namespace neweden

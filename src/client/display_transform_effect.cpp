// SPDX-License-Identifier: GPL-3.0-only
#include "display_transform_effect.h"

#include "display_transform.h"

#include <godot_cpp/classes/rd_shader_source.hpp>
#include <godot_cpp/classes/rd_shader_spirv.hpp>
#include <godot_cpp/classes/rd_uniform.hpp>
#include <godot_cpp/classes/render_data.hpp>
#include <godot_cpp/classes/render_scene_buffers_rd.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/uniform_set_cache_rd.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <cstdint>
#include <cstring>

namespace neweden {

namespace {

constexpr std::uint32_t GroupSide = 8;
// ACES's tone scale darkens middle greys; the scene's lights were set up without it.
constexpr float Exposure = 2.0f;

const char *const ShaderStart = R"glsl(#version 450
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
layout(rgba16f, set = 0, binding = 0) uniform restrict image2D picture;
layout(push_constant, std430) uniform Settings
{
	ivec2 size;
	float exposure;
	float unused;
} params;
)glsl";

const char *const ShaderEnd = R"glsl(
// Godot encodes the picture for the screen after this, so the display's colours go back to linear.
vec3 decoded(vec3 colour)
{
	colour = clamp(colour, 0.0, 1.0);
	return mix(colour / 12.92, pow((colour + 0.055) / 1.055, vec3(2.4)),
			greaterThan(colour, vec3(0.04045)));
}

void main()
{
	ivec2 place = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(place, params.size)))
		return;
	vec4 lit = imageLoad(picture, place);
	vec4 shown = ocioDisplay(vec4(lit.rgb * params.exposure, 1.0));
	imageStore(picture, place, vec4(decoded(shown.rgb), lit.a));
}
)glsl";

} // namespace

DisplayTransformEffect::DisplayTransformEffect()
{
    set_effect_callback_type(EFFECT_CALLBACK_TYPE_POST_TRANSPARENT);
}

DisplayTransformEffect::~DisplayTransformEffect()
{
    // The pipeline goes with its shader.
    if (m_device && m_shader.is_valid())
        m_device->free_rid(m_shader);
}

bool DisplayTransformEffect::prepare()
{
    m_device = godot::RenderingServer::get_singleton()->get_rendering_device();
    if (!m_device) {
        godot::UtilityFunctions::push_error(
                "OpenColorIO's display transform needs the Forward+ or Mobile renderer");
        return false;
    }
    godot::Ref<godot::RDShaderSource> source;
    source.instantiate();
    source->set_language(godot::RenderingDevice::SHADER_LANGUAGE_GLSL);
    source->set_stage_source(godot::RenderingDevice::SHADER_STAGE_COMPUTE,
                             godot::String(ShaderStart) + DisplayTransform + ShaderEnd);
    const godot::Ref<godot::RDShaderSPIRV> code = m_device->shader_compile_spirv_from_source(source);
    const godot::String error = code.is_valid()
            ? code->get_stage_compile_error(godot::RenderingDevice::SHADER_STAGE_COMPUTE)
            : godot::String("no result");
    if (!error.is_empty()) {
        godot::UtilityFunctions::push_error("OpenColorIO's display transform doesn't compile: ",
                                            error);
        return false;
    }
    m_shader = m_device->shader_create_from_spirv(code, "OpenColorIO display transform");
    if (m_shader.is_valid())
        m_pipeline = m_device->compute_pipeline_create(m_shader);
    if (!m_pipeline.is_valid()) {
        godot::UtilityFunctions::push_error("OpenColorIO's display transform can't be set up");
        return false;
    }
    return true;
}

void DisplayTransformEffect::_render_callback(int32_t type, godot::RenderData *data)
{
    if (type != EFFECT_CALLBACK_TYPE_POST_TRANSPARENT || m_failed || !data)
        return;
    if (!m_pipeline.is_valid() && !prepare()) {
        m_failed = true;
        return;
    }
    auto *buffers = godot::Object::cast_to<godot::RenderSceneBuffersRD>(
            data->get_render_scene_buffers().ptr());
    if (!buffers)
        return;
    const godot::Vector2i size = buffers->get_internal_size();
    if (size.x <= 0 || size.y <= 0)
        return;

    struct Settings
    {
        std::int32_t width;
        std::int32_t height;
        float exposure;
        float unused;
    };
    const Settings settings{size.x, size.y, Exposure, 0};
    godot::PackedByteArray constants;
    constants.resize(sizeof(settings));
    std::memcpy(constants.ptrw(), &settings, sizeof(settings));
    const auto groups = [](std::int32_t side) {
        return (std::uint32_t(side) + GroupSide - 1) / GroupSide;
    };

    for (std::uint32_t view = 0; view < buffers->get_view_count(); ++view) {
        godot::Ref<godot::RDUniform> image;
        image.instantiate();
        image->set_uniform_type(godot::RenderingDevice::UNIFORM_TYPE_IMAGE);
        image->set_binding(0);
        image->add_id(buffers->get_color_layer(view));
        godot::TypedArray<godot::Ref<godot::RDUniform>> uniforms;
        uniforms.push_back(image);
        const godot::RID set = godot::UniformSetCacheRD::get_cache(m_shader, 0, uniforms);

        const std::int64_t list = m_device->compute_list_begin();
        m_device->compute_list_bind_compute_pipeline(list, m_pipeline);
        m_device->compute_list_bind_uniform_set(list, set, 0);
        m_device->compute_list_set_push_constant(list, constants,
                                                 std::uint32_t(constants.size()));
        m_device->compute_list_dispatch(list, groups(size.x), groups(size.y), 1);
        m_device->compute_list_end();
    }
}

} // namespace neweden

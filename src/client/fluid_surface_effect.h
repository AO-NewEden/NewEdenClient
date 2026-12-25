// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <godot_cpp/classes/compositor_effect.hpp>
#include <godot_cpp/classes/render_data.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <godot_cpp/variant/vector2i.hpp>

#include <array>
#include <atomic>
#include <cstdint>

namespace godot {
class RenderingDevice;
}

namespace neweden {

// Draws simulated water (FallWater) over the scene (game/fluid_surface/, whose shaders the client
// reloads while it runs when they change): the water by ray
// marching its grid, whose surface is where the water reaches a level, and the mist from the
// particles that fly off on their own. It runs on the lit picture, before the display transform.
class FluidSurfaceEffect : public godot::CompositorEffect
{
    GDCLASS(FluidSurfaceEffect, godot::CompositorEffect)

public:
    FluidSurfaceEffect();
    ~FluidSurfaceEffect() override;

    // The particles' buffer, as FallWater keeps it, with the pieces of mist after the water's own;
    // an invalid one draws nothing. Mist is drawn where hardly any of the water's balls cover it.
    void showParticles(const godot::RID &positions, std::uint32_t count);
    // The grid's water, a 3D image; its least corner in the game's coordinates, the metres a cell
    // is wide, and its size in metres. An invalid image draws no water. None of it is drawn below
    // floor, the level of the pool it falls into, whose own surface shows there.
    void showWater(const godot::RID &water, std::array<float, 3> corner, float cell,
                   std::array<float, 3> size, float floor);
    // The water's own colour as sRGB, as bright as the light, and the metres of it that let about
    // a third of the light through: as the playfield's lakes look (waterLookOf()).
    void setWater(const godot::Color &colour, float clear, float light);
    // The way the fall runs (x and z in the game's coordinates) and how fast, for its ripples and
    // streaks, and the textures the liquid shader draws them with.
    void setFlow(std::array<float, 2> way, float speed, const godot::Ref<godot::Texture2D> &ripples,
                 const godot::Ref<godot::Texture2D> &noise);
    // What the water mirrors: an sRGB colour (converted to the working space here) as bright as
    // the light is.
    void setSky(const godot::Color &sky, float light);
    // The sun: the way towards it in Godot's world, its colour as sRGB and its energy.
    void setSun(std::array<float, 3> towards, const godot::Color &colour, float energy);
    // Whether it draws the water's surface itself, or only its mist: false where the water is
    // drawn as a mesh (FallWater's sheet).
    void setDrawsSurface(bool draws) { m_drawsSurface = draws; }

    void _render_callback(int32_t type, godot::RenderData *data) override;

protected:
    static void _bind_methods() {}

private:
    bool prepare(); // on the render thread; false after reporting why
    // Compiles the kernels from their files (game/fluid_surface/) and takes them over; keeps the
    // ones it has and returns false after reporting why if they don't compile.
    bool compileShaders();
    static std::uint64_t shaderTimes(); // when the kernels' files last changed, added up
    void makeImages(godot::Vector2i size);
    void freeImages();

    godot::RenderingDevice *m_device = nullptr;
    std::array<godot::RID, 5> m_shaders{}; // pipelines go with them
    std::array<godot::RID, 5> m_pipelines{};
    godot::RID m_camera; // uniform buffer
    godot::RID m_sampler;
    godot::RID m_linear; // for the water's grid
    std::array<godot::RID, 3> m_images{}; // behind, mist, coverage
    godot::Vector2i m_size;
    godot::RID m_positions;
    godot::RID m_water;
    std::array<float, 3> m_corner{};
    float m_cell = 0;
    std::array<float, 3> m_waterSize{};
    float m_floor = 0; // below which no water is drawn
    std::atomic<bool> m_drawsSurface = true;
    std::array<std::atomic<float>, 3> m_waterColour{};
    std::atomic<float> m_clear = 1;
    std::array<float, 2> m_way{1, 0};
    float m_speed = 0;
    godot::Ref<godot::Texture2D> m_ripples;
    godot::Ref<godot::Texture2D> m_noise;
    godot::RID m_repeating; // a linear sampler for them
    std::atomic<std::uint32_t> m_count = 0;
    std::array<std::atomic<float>, 3> m_sky{};
    std::array<std::atomic<float>, 3> m_sun{}; // the way towards it
    std::array<std::atomic<float>, 3> m_sunLight{}; // in the working space
    bool m_failed = false;
    std::uint64_t m_shaderTimes = 0;
    std::uint32_t m_sinceWatched = 0; // frames
};

} // namespace neweden

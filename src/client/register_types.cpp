// SPDX-License-Identifier: GPL-3.0-only
#include "register_types.h"

#include "display_transform_effect.h"
#include "fall_water.h"
#include "fly_camera.h"
#include "frame_rate_label.h"
#include "import_editor.h"
#include "liquid_surface.h"
#include "playfield_importer.h"
#include "playfield_objects.h"
#include "playfield_terrain.h"
#include "playfield_test.h"
#include "river_water.h"
#include "rubi_ka_sky.h"
#include "sand_storm.h"
#include "sky_depth.h"
#include "snow_fall.h"
#include "sea_surface.h"
#include "startup_label.h"
#include "underwater_view.h"
#include "water_editor.h"
#include "water_nodes.h"

#include <gdextension_interface.h>
#include <godot_cpp/classes/editor_plugin_registration.hpp>
#include <godot_cpp/godot.hpp>

void initialize_neweden(godot::ModuleInitializationLevel level)
{
    if (level == godot::MODULE_INITIALIZATION_LEVEL_EDITOR) {
        GDREGISTER_INTERNAL_CLASS(neweden::WaterGizmos);
        GDREGISTER_INTERNAL_CLASS(neweden::WaterEditor);
        godot::EditorPlugins::add_by_type<neweden::WaterEditor>();
        GDREGISTER_INTERNAL_CLASS(neweden::ImportDialog);
        GDREGISTER_INTERNAL_CLASS(neweden::ImportEditor);
        godot::EditorPlugins::add_by_type<neweden::ImportEditor>();
        return;
    }
    if (level != godot::MODULE_INITIALIZATION_LEVEL_SCENE)
        return;

    // Water is placed in the editor.
    GDREGISTER_CLASS(neweden::Lake);
    GDREGISTER_CLASS(neweden::River);
    GDREGISTER_CLASS(neweden::Waterfall);

    // Runtime classes do nothing while a scene is open in the editor.
    GDREGISTER_RUNTIME_CLASS(neweden::DisplayTransformEffect);
    GDREGISTER_RUNTIME_CLASS(neweden::FallWater);
    GDREGISTER_RUNTIME_CLASS(neweden::FluidSurfaceEffect);
    GDREGISTER_RUNTIME_CLASS(neweden::FlyCamera);
    GDREGISTER_RUNTIME_CLASS(neweden::FrameRateLabel);
    GDREGISTER_RUNTIME_CLASS(neweden::LiquidSurface);
    GDREGISTER_RUNTIME_CLASS(neweden::PlayfieldImporter);
    GDREGISTER_RUNTIME_CLASS(neweden::PlayfieldObjects);
    GDREGISTER_RUNTIME_CLASS(neweden::PlayfieldTerrain);
    GDREGISTER_RUNTIME_CLASS(neweden::PlayfieldTest);
    GDREGISTER_RUNTIME_CLASS(neweden::RiverWater);
    GDREGISTER_RUNTIME_CLASS(neweden::RubiKaSky);
    GDREGISTER_RUNTIME_CLASS(neweden::SandStorm);
    GDREGISTER_RUNTIME_CLASS(neweden::SnowFall);
    GDREGISTER_RUNTIME_CLASS(neweden::SkyDepth);
    GDREGISTER_RUNTIME_CLASS(neweden::SeaSurface);
    GDREGISTER_RUNTIME_CLASS(neweden::StartupLabel);
    GDREGISTER_RUNTIME_CLASS(neweden::UnderwaterView);
}

void uninitialize_neweden(godot::ModuleInitializationLevel)
{
}

extern "C" GDExtensionBool GDE_EXPORT neweden_library_init(
        GDExtensionInterfaceGetProcAddress getProcAddress,
        GDExtensionClassLibraryPtr library,
        GDExtensionInitialization *initialization)
{
    godot::GDExtensionBinding::InitObject init(getProcAddress, library, initialization);

    init.register_initializer(initialize_neweden);
    init.register_terminator(uninitialize_neweden);
    init.set_minimum_library_initialization_level(godot::MODULE_INITIALIZATION_LEVEL_SCENE);

    return init.init();
}

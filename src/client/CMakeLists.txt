# SPDX-License-Identifier: GPL-3.0-only
add_library(neweden SHARED
    dds_image.cpp
    dds_image.h
    display_transform.h
    display_transform_effect.cpp
    display_transform_effect.h
    fall_water.cpp
    fall_water.h
    fall_water_kernels.h
    fluid_surface_effect.cpp
    fluid_surface_effect.h
    fly_camera.cpp
    fly_camera.h
    frame_rate_label.cpp
    frame_rate_label.h
    godot_colour.h
    ground_tiles.cpp
    ground_tiles.h
    import_editor.cpp
    import_editor.h
    import_files.cpp
    import_files.h
    liquid_surface.cpp
    liquid_surface.h
    object_look.cpp
    object_look.h
    object_textures.cpp
    object_textures.h
    packed_bytes.h
    playfield_importer.cpp
    playfield_importer.h
    playfield_objects.cpp
    playfield_objects.h
    playfield_scene.cpp
    playfield_scene.h
    playfield_terrain.cpp
    playfield_terrain.h
    playfield_test.cpp
    playfield_test.h
    register_types.cpp
    register_types.h
    river_water.cpp
    river_water.h
    river_water_kernels.h
    rubi_ka_sky.cpp
    rubi_ka_sky.h
    sand_storm.cpp
    sand_storm.h
    sea_surface.cpp
    sea_surface.h
    sky_depth.cpp
    sky_depth.h
    sky_pictures.cpp
    sky_pictures.h
    snow_fall.cpp
    snow_fall.h
    startup_label.cpp
    startup_label.h
    underwater_view.cpp
    underwater_view.h
    water_editor.cpp
    water_editor.h
    water_nodes.cpp
    water_nodes.h
)

target_compile_features(neweden PRIVATE cxx_std_20)
target_compile_definitions(neweden PRIVATE NEWEDEN_VERSION="${PROJECT_VERSION}")
target_compile_options(neweden PRIVATE -Wall -Wextra)
target_link_libraries(neweden PRIVATE godot-cpp neweden-data)

if(WIN32)
    # Players don't have the MinGW runtime libraries.
    target_link_options(neweden PRIVATE -static)
endif()

string(TOLOWER "${CMAKE_SYSTEM_NAME}" NEWEDEN_PLATFORM)

# Must match the paths in game/neweden.gdextension.
set_target_properties(neweden PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    PREFIX "lib"
    OUTPUT_NAME "neweden.${NEWEDEN_PLATFORM}.${NEWEDEN_GODOT_TARGET}.x86_64"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/game/bin"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/game/bin"
)

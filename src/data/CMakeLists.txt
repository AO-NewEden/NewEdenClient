# SPDX-License-Identifier: GPL-3.0-only
# Game file reading. Must not depend on Godot.
add_library(neweden-data STATIC
    aurora.cpp
    aurora.h
    background_work.cpp
    background_work.h
    biome.cpp
    biome.h
    byte_reader.h
    chance.h
    cirrus_map.cpp
    cirrus_map.h
    colour.h
    dds_file.cpp
    dds_file.h
    fall_lip.cpp
    fall_lip.h
    fall_sheet.cpp
    fall_sheet.h
    fall_stream.cpp
    fall_stream.h
    image_file.cpp
    image_file.h
    lamp.cpp
    lamp.h
    lava_vents.cpp
    lava_vents.h
    liquid_flow.cpp
    liquid_flow.h
    liquid_shape.cpp
    liquid_shape.h
    little_endian.h
    mipmaps.cpp
    mipmaps.h
    misplaced.cpp
    misplaced.h
    model.cpp
    model.h
    model_changes.cpp
    model_changes.h
    name_table.cpp
    name_table.h
    object_archive.cpp
    object_archive.h
    object_layout.cpp
    object_layout.h
    original_texture.cpp
    original_texture.h
    pipe.cpp
    pipe.h
    placed_objects.cpp
    placed_objects.h
    placed_water.cpp
    placed_water.h
    playfield_ground.cpp
    playfield_ground.h
    playfield_water.cpp
    playfield_water.h
    png_text.cpp
    png_text.h
    resource_database.cpp
    resource_database.h
    river_ends.cpp
    river_ends.h
    river_grid.cpp
    river_grid.h
    river_mesh.cpp
    river_mesh.h
    river_path.cpp
    river_path.h
    sea_map.cpp
    sea_map.h
    shallow_water.cpp
    shallow_water.h
    sky_dome.cpp
    sky_dome.h
    sky_motion.cpp
    sky_motion.h
    snow_cover.cpp
    snow_cover.h
    snow_free.cpp
    snow_free.h
    snowless.cpp
    snowless.h
    texture_cache.cpp
    texture_cache.h
    texture_compressor.cpp
    texture_compressor.h
    toxic_glow.cpp
    toxic_glow.h
    water_bodies.cpp
    water_bodies.h
    water_layout.cpp
    water_layout.h
    water_mesh.cpp
    water_mesh.h
    weather.cpp
    weather.h
    working_colour.h
)

target_compile_features(neweden-data PUBLIC cxx_std_20)
target_compile_options(neweden-data PRIVATE -Wall -Wextra)
target_include_directories(neweden-data PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(neweden-data SYSTEM PRIVATE "${CMAKE_SOURCE_DIR}/third_party/stb")
target_link_libraries(neweden-data PRIVATE bc7enc ZLIB::ZLIBSTATIC PUBLIC Threads::Threads)
set_target_properties(neweden-data PROPERTIES POSITION_INDEPENDENT_CODE ON)

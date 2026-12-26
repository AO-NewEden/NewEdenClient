# SPDX-License-Identifier: GPL-3.0-only
find_package(Catch2 3 REQUIRED)
include(Catch)

# On its own, so that our warnings don't apply to it.
add_library(bc7decomp STATIC "${CMAKE_SOURCE_DIR}/third_party/bc7enc_rdo/bc7decomp.cpp")

add_executable(neweden-data-tests
    aurora_test.cpp
    background_work_test.cpp
    cirrus_map_test.cpp
    colour_test.cpp
    dds_file_test.cpp
    fall_sheet_test.cpp
    fall_stream_test.cpp
    image_file_test.cpp
    imported_data_test.cpp
    lamp_test.cpp
    lava_vents_test.cpp
    liquid_flow_test.cpp
    liquid_shape_test.cpp
    misplaced_test.cpp
    model_changes_test.cpp
    model_test.cpp
    name_table_test.cpp
    object_archive_test.cpp
    object_layout_test.cpp
    original_texture_test.cpp
    pipe_test.cpp
    placed_objects_test.cpp
    placed_water_test.cpp
    playfield_ground_test.cpp
    playfield_water_test.cpp
    png_text_test.cpp
    resource_database_test.cpp
    river_grid_test.cpp
    river_mesh_test.cpp
    river_path_test.cpp
    sea_map_test.cpp
    shallow_water_test.cpp
    sky_dome_test.cpp
    sky_motion_test.cpp
    snow_cover_test.cpp
    snow_free_test.cpp
    snowless_test.cpp
    texture_cache_test.cpp
    texture_compressor_test.cpp
    toxic_glow_test.cpp
    water_bodies_test.cpp
    water_layout_test.cpp
    water_mesh_test.cpp
    weather_test.cpp
)
target_compile_options(neweden-data-tests PRIVATE -Wall -Wextra)
target_compile_definitions(neweden-data-tests PRIVATE
    TEST_FOLDER="${CMAKE_CURRENT_BINARY_DIR}/files"
    CHANGES_FOLDER="${CMAKE_SOURCE_DIR}/game/changes"
    MODEL_CHANGES_FILE="${CMAKE_SOURCE_DIR}/game/model_changes.txt"
    SNOWLESS_FILE="${CMAKE_SOURCE_DIR}/game/white_christmas.txt"
)
target_link_libraries(neweden-data-tests PRIVATE
    neweden-data
    bc7decomp
    bc7enc
    Catch2::Catch2WithMain
    ZLIB::ZLIBSTATIC
)

catch_discover_tests(neweden-data-tests)

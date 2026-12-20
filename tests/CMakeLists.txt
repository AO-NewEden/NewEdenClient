# SPDX-License-Identifier: GPL-3.0-only
find_package(Catch2 3 REQUIRED)
include(Catch)

add_executable(neweden-data-tests
    playfield_ground_test.cpp
    playfield_water_test.cpp
    resource_database_test.cpp
    sea_map_test.cpp
)
target_compile_options(neweden-data-tests PRIVATE -Wall -Wextra)
target_compile_definitions(neweden-data-tests PRIVATE
    TEST_FOLDER="${CMAKE_CURRENT_BINARY_DIR}/files"
)
target_link_libraries(neweden-data-tests PRIVATE
    neweden-data
    Catch2::Catch2WithMain
    ZLIB::ZLIBSTATIC
)

catch_discover_tests(neweden-data-tests)

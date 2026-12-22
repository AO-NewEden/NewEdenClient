# SPDX-License-Identifier: GPL-3.0-only
cmake_minimum_required(VERSION 3.25)

project(NewEdenClient VERSION 0.1.0 LANGUAGES C CXX)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR "Build in a separate folder: cmake --preset <name> -B <folder>")
endif()

foreach(file bc7enc_rdo/bc7enc.cpp godot-cpp/CMakeLists.txt stb/stb_image.h zlib/CMakeLists.txt)
    if(NOT EXISTS "${CMAKE_SOURCE_DIR}/third_party/${file}")
        message(FATAL_ERROR "third_party/${file} is missing. Run: git submodule update --init")
    endif()
endforeach()

# Godot loads debug libraries in the editor and release libraries in exported games.
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    set(NEWEDEN_GODOT_TARGET template_release)
else()
    set(NEWEDEN_GODOT_TARGET template_debug)
endif()

set(GODOTCPP_TARGET ${NEWEDEN_GODOT_TARGET} CACHE STRING "godot-cpp build target" FORCE)
set(GODOTCPP_API_VERSION "4.7" CACHE STRING "Oldest Godot version the client supports")
# Some Linux distributions build Godot without its deprecated functions.
set(GODOTCPP_DEPRECATED OFF CACHE BOOL "Use functions that Godot has deprecated" FORCE)
set(GODOTCPP_SYSTEM_HEADERS ON CACHE BOOL "Keep godot-cpp's own warnings out of our build")

add_subdirectory(third_party/godot-cpp EXCLUDE_FROM_ALL)

# The same zlib on every platform. Godot has its own copy, so ours must stay hidden.
set(ZLIB_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ZLIB_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(ZLIB_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/zlib EXCLUDE_FROM_ALL)
set_target_properties(zlibstatic PROPERTIES
    C_VISIBILITY_PRESET hidden
    POSITION_INDEPENDENT_CODE ON
)

# Compresses textures. Godot's own compressors are missing from exported games. The library's build
# file makes its command line tool, so only the files we need are built here.
add_library(bc7enc STATIC EXCLUDE_FROM_ALL
    third_party/bc7enc_rdo/bc7enc.cpp
    third_party/bc7enc_rdo/rgbcx.cpp
)
target_compile_features(bc7enc PRIVATE cxx_std_20)
target_include_directories(bc7enc SYSTEM INTERFACE third_party/bc7enc_rdo)
set_target_properties(bc7enc PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    POSITION_INDEPENDENT_CODE ON
)
if(NOT MSVC)
    # Far too slow to use without this, even in debug builds.
    target_compile_options(bc7enc PRIVATE -O2)
endif()

find_package(Threads REQUIRED)

add_subdirectory(src/data)
add_subdirectory(src/client)
add_subdirectory(tools/colour)
add_subdirectory(tools/rdbinfo)
add_subdirectory(tools/textures)

option(NEWEDEN_TESTS "Build the tests (needs Catch2)" OFF)
if(NEWEDEN_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.25)

project(NewEdenClient VERSION 0.1.0 LANGUAGES CXX)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR "Build in a separate folder: cmake --preset <name> -B <folder>")
endif()

if(NOT EXISTS "${CMAKE_SOURCE_DIR}/third_party/godot-cpp/CMakeLists.txt")
    message(FATAL_ERROR "godot-cpp is missing. Run: git submodule update --init")
endif()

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
add_subdirectory(src/data)
add_subdirectory(src/client)
add_subdirectory(tools/rdbinfo)

option(NEWEDEN_TESTS "Build the tests (needs Catch2)" OFF)
if(NEWEDEN_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

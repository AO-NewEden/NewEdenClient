# SPDX-License-Identifier: MIT
# Game file reading. Must not depend on Godot.
add_library(neweden-data STATIC
    resource_database.cpp
    resource_database.h
)

target_compile_features(neweden-data PUBLIC cxx_std_20)
target_compile_options(neweden-data PRIVATE -Wall -Wextra)
target_include_directories(neweden-data PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
set_target_properties(neweden-data PROPERTIES POSITION_INDEPENDENT_CODE ON)

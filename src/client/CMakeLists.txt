# SPDX-License-Identifier: GPL-3.0-only
add_library(neweden SHARED
    register_types.cpp
    register_types.h
    startup_label.cpp
    startup_label.h
)

target_compile_features(neweden PRIVATE cxx_std_20)
target_compile_definitions(neweden PRIVATE NEWEDEN_VERSION="${PROJECT_VERSION}")
target_compile_options(neweden PRIVATE -Wall -Wextra)
target_link_libraries(neweden PRIVATE godot-cpp)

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

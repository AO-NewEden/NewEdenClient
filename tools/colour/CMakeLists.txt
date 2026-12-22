# SPDX-License-Identifier: GPL-3.0-only
# Only needed when the colour configuration changes: its files are in the repository, so neither
# players nor other builds need OpenColorIO.
find_package(OpenColorIO CONFIG QUIET)
if(NOT OpenColorIO_FOUND OR CMAKE_CROSSCOMPILING)
    return()
endif()

add_executable(neweden-colour EXCLUDE_FROM_ALL main.cpp)
target_compile_features(neweden-colour PRIVATE cxx_std_20)
target_compile_options(neweden-colour PRIVATE -Wall -Wextra)
target_link_libraries(neweden-colour PRIVATE OpenColorIO::OpenColorIO)

add_custom_target(colour
    COMMAND neweden-colour "${CMAKE_SOURCE_DIR}"
    COMMENT "Writing the colour files from OpenColorIO"
    VERBATIM
)

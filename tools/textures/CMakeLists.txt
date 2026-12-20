# SPDX-License-Identifier: GPL-3.0-only
add_executable(neweden-textures main.cpp)
target_compile_options(neweden-textures PRIVATE -Wall -Wextra)
target_link_libraries(neweden-textures PRIVATE neweden-data)

if(WIN32)
    target_link_options(neweden-textures PRIVATE -static)
endif()

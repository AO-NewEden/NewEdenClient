# SPDX-License-Identifier: GPL-3.0-only
add_executable(rdbinfo main.cpp)
target_compile_options(rdbinfo PRIVATE -Wall -Wextra)
target_link_libraries(rdbinfo PRIVATE neweden-data)

if(WIN32)
    target_link_options(rdbinfo PRIVATE -static)
endif()

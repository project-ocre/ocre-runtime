# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Unity, built for the board. Include it after project().

add_library(Unity STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../../Unity/src/unity.c
)

# Without the options of Zephyr, it is built for the default processor of the compiler

target_link_libraries(Unity PUBLIC zephyr_interface)

# This is needed together with the above. See unity_config.h

target_compile_definitions(Unity PUBLIC UNITY_INCLUDE_CONFIG_H)

# Do not lose the results of the previous tests if one of them crashes or hangs, as on Linux and NuttX

target_compile_definitions(Unity PUBLIC UNITY_USE_FLUSH_STDOUT)

target_include_directories(Unity PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../../Unity/src
    ${CMAKE_CURRENT_LIST_DIR}
)

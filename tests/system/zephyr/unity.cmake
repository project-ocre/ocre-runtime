# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Unity, built for the board. Include it after project().

# The program that QEMU loads is merged.hex: check qemu.cmake. Zephyr only knows that QEMU needs zephyr.elf, so without
# this "west build -t run" would run the program from before the last change.
if(TARGET mergehex)
    foreach(target run_qemu debugserver_qemu)
        if(TARGET ${target})
            add_dependencies(${target} mergehex)
        endif()
    endforeach()
endif()

add_library(Unity STATIC
    ${CMAKE_CURRENT_LIST_DIR}/../../Unity/src/unity.c
)

# Without the options of Zephyr, it is built for the default processor of the compiler

target_link_libraries(Unity PUBLIC zephyr_interface)

# This is needed together with the above. See unity_config.h

target_compile_definitions(Unity PUBLIC UNITY_INCLUDE_CONFIG_H)

# Do not lose the results of the previous tests if one of them crashes or hangs, as on Linux and NuttX

target_compile_definitions(Unity PUBLIC UNITY_USE_FLUSH_STDOUT)

# Unity only does this by itself if a long has 64 bits

target_compile_definitions(Unity PUBLIC UNITY_SUPPORT_64)

target_include_directories(Unity PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/../../Unity/src
    ${CMAKE_CURRENT_LIST_DIR}
)

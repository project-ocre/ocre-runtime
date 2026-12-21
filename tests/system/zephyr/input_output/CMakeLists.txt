# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

list(APPEND ZEPHYR_EXTRA_MODULES ${CMAKE_CURRENT_LIST_DIR}/../../../..)

list(APPEND EXTRA_DTC_OVERLAY_FILE fstab.overlay)

list(APPEND OCRE_SDK_PRELOADED_IMAGES
    "print_args.wasm"
    "cat.wasm"
    "blinky.wasm"
)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})

project (ocre_system_test_container)

add_library(Unity STATIC
    ../../../../tests/Unity/src/unity.c
)

target_link_libraries(Unity PUBLIC zephyr_interface)

target_compile_definitions(Unity PUBLIC UNITY_INCLUDE_CONFIG_H)

target_include_directories(Unity PUBLIC
    ../../../../tests/Unity/src
    ${CMAKE_CURRENT_LIST_DIR}
)

target_sources(app
    PRIVATE
    ../../input_output.c
)

target_link_libraries(app
    PUBLIC
    OcreCore
    Unity
)

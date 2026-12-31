# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

list(APPEND ZEPHYR_EXTRA_MODULES ${CMAKE_CURRENT_LIST_DIR}/../../../..)

list(APPEND EXTRA_DTC_OVERLAY_FILE fstab.overlay)

list(APPEND OCRE_SDK_PRELOADED_IMAGES
    "print_args"
    "return0"
)

include(../qemu.cmake)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})

project (ocre_system_test_lib)

include(../unity.cmake)

target_sources(app
    PRIVATE
    ../../lib.c
)

target_link_libraries(app
    PUBLIC
    OcreCore
    OcreOci
    Unity
)

# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

list(APPEND ZEPHYR_EXTRA_MODULES ${CMAKE_CURRENT_LIST_DIR}/../../../..)

list(APPEND EXTRA_DTC_OVERLAY_FILE fstab.overlay)

list(APPEND OCRE_SDK_PRELOADED_IMAGES
    "return0"
    "return1"
    "sleep5_return0"
    "hello-world"
    "filesystem"
)

include(../qemu.cmake)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})

project (ocre_system_test_context)

include(../unity.cmake)

target_sources(app
    PRIVATE
    ../../context.c
)

target_link_libraries(app
    PUBLIC
    OcreCore
    # The hash, for the images that the tests make
    OcreOci
    OcrePlatform
    Unity
)

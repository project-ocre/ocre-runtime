# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

list(APPEND ZEPHYR_EXTRA_MODULES ${CMAKE_CURRENT_LIST_DIR}/../../../..)

list(APPEND EXTRA_DTC_OVERLAY_FILE fstab.overlay)

list(APPEND OCRE_SDK_PRELOADED_IMAGES
    "print_args"
    "cat"
)

include(../qemu.cmake)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})

project (ocre_system_test_shell)

include(../unity.cmake)

target_sources(app
    PRIVATE
    main.c
    # The command of the firmware is what is tested
    ../../../../src/samples/firmware/zephyr/shell.c
)

target_link_libraries(app
    PUBLIC
    OcreCore
    OcrePlatform
    OcreRuntimeWamr
    OcreShell
    Unity
)

target_link_libraries(OcreShell
    PUBLIC
    zephyr_interface
    OcreCore
)

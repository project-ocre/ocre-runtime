# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

list(APPEND ZEPHYR_EXTRA_MODULES ${CMAKE_CURRENT_LIST_DIR}/../../../..)

list(APPEND EXTRA_DTC_OVERLAY_FILE fstab.overlay)

include(${CMAKE_CURRENT_LIST_DIR}/../../apps/libc_apps.cmake)

include(../qemu.cmake)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})

project (ocre_system_test_vfs)

include(../unity.cmake)

target_sources(app
    PRIVATE
    ../../vfs.c
    ${OCRE_DOCS_EXAMPLES_DIR}/temperature.c
)

target_include_directories(app
    PRIVATE
    ${OCRE_DOCS_EXAMPLES_DIR}
)

target_link_libraries(app
    PUBLIC
    OcreCore
    OcreVfs
    Unity
)

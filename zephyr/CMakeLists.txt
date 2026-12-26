# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# This file allows OCRE to be included as a Zephyr module.

cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})

set (WAMR_BUILD_PLATFORM "zephyr")

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_C_STANDARD 99)
set(CMAKE_CXX_STANDARD 17)

include (wamr.cmake)

add_subdirectory(../src/uthash "uthash")
add_subdirectory(../src/common "ocre-common")
add_subdirectory(../src/ocre "ocre-core")
add_subdirectory(../src/runtime "ocre-runtime")

if(CONFIG_OCRE_VFS)
    add_subdirectory(../src/vfs "ocre-vfs")
endif()

add_subdirectory(../src/runtime/wamr-wasip1 "ocre-runtime-wamr-wasip1")
add_subdirectory(../src/platform/zephyr "ocre-zephyr")

if(CONFIG_OCRE_SHELL)
    message(STATUS "Shell is enabled")
    add_subdirectory(../src/shell "ocre-shell")
    add_subdirectory(../src/programs/zephyr "ocre-programs-zephyr")
endif()

if(CONFIG_OCRE_STORAGE_PARTITION)
    include(storage_partition.cmake)
endif()

target_link_libraries(OcreCommon PUBLIC zephyr_interface)

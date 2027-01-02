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

# The module mbedtls has defaults for these too, and the ones of the first module count. In an application that adds Ocre
# as an extra module, this is mbedtls. Kconfig cannot change the order.
if(CONFIG_OCRE_DOWNLOAD_HTTPS AND CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN LESS 16384)
    message(WARNING "A download with https fails if the server sends more than "
        "${CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN} bytes at once. Most servers do, so set "
        "CONFIG_MBEDTLS_SSL_IN_CONTENT_LEN=16384, unless you control the server.")
endif()

if(CONFIG_OCRE_DOWNLOAD_HTTPS AND CONFIG_MBEDTLS_PSA_STATIC_KEY_SLOTS)
    message(WARNING "The firmware reserves RAM for ${CONFIG_MBEDTLS_PSA_KEY_SLOT_COUNT} keys of the largest size. "
        "To only use it when there is a key, set CONFIG_MBEDTLS_PSA_STATIC_KEY_SLOTS=n.")
endif()

if(CONFIG_OCRE_REMOTE_TLS)
    math(EXPR OCRE_KEY_SLOTS "5 * ${CONFIG_OCRE_REMOTE_MAX_CLIENTS} + 14")
    if(CONFIG_MBEDTLS_PSA_KEY_SLOT_COUNT LESS OCRE_KEY_SLOTS)
        message(WARNING "There are not enough places for the keys of all the remote commands, so some of them can fail. "
            "Set CONFIG_MBEDTLS_PSA_KEY_SLOT_COUNT=${OCRE_KEY_SLOTS}.")
    endif()
endif()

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

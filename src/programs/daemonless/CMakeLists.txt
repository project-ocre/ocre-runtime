# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

project (ocre_daemonless LANGUAGES C)

# Implementation of the Ocre Library API without a daemon. Do not mix with OcreCore.
add_library(OcreDaemonless
    connection.c
    ../daemon/client/client.c
    ../daemon/client/terminal.c
)

target_link_libraries(OcreDaemonless PUBLIC OcreContainerProcess)

add_executable(ocre
    ocre.c
)

target_link_libraries(ocre
    PRIVATE
    OcreShell
    OcreDaemonless
)

# For the packages of the distributions: each user has a directory. Otherwise, it is in the build directory.
if (OCRE_SYSTEM_PATHS)
    target_sources(ocre PRIVATE user_directory.c)
    target_compile_definitions(ocre PRIVATE OCRE_USER_DIRECTORY)
endif()

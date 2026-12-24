# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

project (ocre_daemonless LANGUAGES C)

# Implementation of the Ocre Library API without a daemon. Do not mix with OcreCore.
add_library(OcreDaemonless
    connection.c
    ../daemon/client/attach.c
    ../daemon/client/client.c
    ../../ocre/util/detach_keys.c
)

target_link_libraries(OcreDaemonless PUBLIC OcreContainerProcess OcreOutput)

add_executable(ocre
    ocre.c
)

target_link_libraries(ocre
    PRIVATE
    OcreShell
    OcreDaemonless
)

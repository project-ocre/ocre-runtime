# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

add_library(OcreShell)

target_sources(OcreShell
    PRIVATE
    print.c
    shell.c
    image.c
    image_file.c
    registry.c
    volume.c
    container.c
    container/attach.c
    container/create.c
    container/logs.c
    container/ps.c
    container/stop.c
)

target_include_directories(OcreShell
    PRIVATE
    ../ocre/include
    ../runtime/include
    PUBLIC
    include
)

target_link_libraries(OcreShell
    PUBLIC
    OcreCommon
    OcrePlatform
)

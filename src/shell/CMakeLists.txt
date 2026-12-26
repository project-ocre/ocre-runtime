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
    ../common/include
    ../ocre/include
    ../runtime/include
    PUBLIC
    include
)

# The command for the Zephyr shell
if(CONFIG_OCRE_SHELL)
    target_sources(OcreShell
        PRIVATE
        zephyr.c
    )

    target_link_libraries(OcreShell
        PRIVATE
        OcrePlatform
        OcrePull
    )
endif()

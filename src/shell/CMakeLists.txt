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
    image/ls.c
    image/pull.c
    image/rm.c
    volume.c
    container.c
    container/attach.c
    container/create.c
    container/kill.c
    container/logs.c
    container/pause.c
    container/ps.c
    container/rm.c
    container/start.c
    container/stop.c
    container/unpause.c
    container/wait.c
    ../ocre/sha256/sha256.c
    ../ocre/util/sha256_file.c
)

target_include_directories(OcreShell
    PRIVATE
    ../common/include
    ../ocre/include
    ../runtime/include
    PUBLIC
    include
)

# To download images
target_link_libraries(OcreShell
    PRIVATE
    OcrePlatformDownload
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
    )
endif()

# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

# Shared by the client, the daemon, and the unit tests. From the rest of Ocre, it only needs the platform and the errors.
add_library(OcreIpc STATIC)

target_sources(OcreIpc
    PRIVATE
    protocol.c
    transport.c
)

target_include_directories(OcreIpc
    PUBLIC
    include
)

target_link_libraries(OcreIpc
    PRIVATE
    OcrePlatform
    PUBLIC
    OcreCommon
)

# For the packages of the distributions
if (OCRE_SYSTEM_PATHS)
    target_compile_definitions(OcreIpc PUBLIC OCRE_IPC_DEFAULT_SOCKET_PATH="/run/ocre/ocre.sock")
endif()

# For the clients that are not on the same system. Only the programs that have these need it.
if(NOT ZEPHYR_BASE)
    add_library(OcreRemote STATIC)

    target_sources(OcreRemote
        PRIVATE
        address.c
        channel.c
        key.c
        remote.c
        tcp.c
    )

    target_link_libraries(OcreRemote
        PRIVATE
        OcrePlatform
        PUBLIC
        OcreCommon
        OcreIpc
        OcrePlatformTls
    )
endif()

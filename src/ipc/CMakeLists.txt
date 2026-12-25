# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

# Shared by the client, the daemon, and the unit tests. Does not depend on the rest of Ocre.
add_library(OcreIpc STATIC)

target_sources(OcreIpc
    PRIVATE
    protocol.c
    transport.c
    zcbor/src/zcbor_encode.c
    zcbor/src/zcbor_decode.c
    zcbor/src/zcbor_common.c
)

target_include_directories(OcreIpc
    PRIVATE
    zcbor/include
    PUBLIC
    include
)

# For the packages of the distributions
if (OCRE_SYSTEM_PATHS)
    target_compile_definitions(OcreIpc PUBLIC OCRE_IPC_DEFAULT_SOCKET_PATH="/run/ocre/ocre.sock")
endif()

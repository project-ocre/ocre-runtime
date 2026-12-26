# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

set(THREADS_PREFER_PTHREAD_FLAG TRUE)
find_package(Threads)

add_library(OcreClient)

target_sources(OcreClient
    PRIVATE
    ../../../ocre/container_config.c
    ../../../ocre/util/detach_keys.c
    ../../../ocre/util/string_array.c
    attach.c
    client.c
    socket.c
)

target_include_directories(OcreClient
    PUBLIC
    ../../../ocre/include
    ../../../runtime/include
)

target_link_libraries(OcreClient
    PRIVATE
    OcreIpc
    uthash
    Threads::Threads
    PUBLIC
    OcreCommon
)

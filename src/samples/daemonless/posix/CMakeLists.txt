# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

project (ocre_daemonless LANGUAGES C)

add_executable(ocre
    ocre.c
    download_file.c
)

target_link_libraries(ocre
    PUBLIC
    OcreCore
    OcreShell
)

set(THREADS_PREFER_PTHREAD_FLAG TRUE)
find_package(Threads)
target_link_libraries(ocre PRIVATE Threads::Threads)

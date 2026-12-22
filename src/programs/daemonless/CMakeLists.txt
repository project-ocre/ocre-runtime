# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

project (ocre_daemonless LANGUAGES C)

set(THREADS_PREFER_PTHREAD_FLAG TRUE)
find_package(Threads)

# implementation of the Ocre Library API without a daemon. Do not mix with OcreCore.
add_library(OcreDaemonless)

target_sources(OcreDaemonless
    PRIVATE
    backend.c
    process.c
    state.c
    ../../ocre/container.c
    ../../ocre/util/names.c
    ../../ocre/util/rm_rf.c
    ../../ocre/util/string_array.c
    ../../ocre/util/volumes.c
)

# The process of a container runs it with the code of the library. But backend.c has functions with the same names, which
# are the ones for the user, so these two files use other names for them.
set(OCRE_CONTAINER_FUNCTIONS
    start get_status get_id get_image is_detached pause unpause stop kill wait logs
)
list(TRANSFORM OCRE_CONTAINER_FUNCTIONS REPLACE "(.+)" "ocre_container_\\1=process_container_\\1")

set_source_files_properties(process.c ../../ocre/container.c PROPERTIES
    COMPILE_DEFINITIONS "${OCRE_CONTAINER_FUNCTIONS}"
)

target_link_libraries(OcreDaemonless
    PRIVATE
    OcreIpc
    OcreOutput
    OcrePlatform
    OcreRuntimeWamr
    uthash
    Threads::Threads
    PUBLIC
    OcreCommon
)

target_include_directories(OcreDaemonless
    PUBLIC
    ../../ocre/include
    ../../runtime/include
)

add_executable(ocre
    ocre.c
)

target_link_libraries(ocre
    PRIVATE
    OcreShell
    OcreDaemonless
)

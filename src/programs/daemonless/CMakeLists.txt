# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

project (ocre_daemonless LANGUAGES C)

set(THREADS_PREFER_PTHREAD_FLAG TRUE)
find_package(Threads)

# The process of a container: the library, and the server of the daemon
add_library(OcreContainerProcess STATIC
    ../common/process.c
    ../common/store.c
    ../daemon/ocred/containers.c
    ../daemon/ocred/handlers.c
    ../daemon/ocred/log_file.c
    ../daemon/ocred/server.c
    ../../ocre/container.c
    ../../ocre/container_config.c
    ../../ocre/context.c
    ../../ocre/ocre.c
    ../../ocre/util/container_directory.c
    ../../ocre/util/names.c
    ../../ocre/util/rm_rf.c
    ../../ocre/util/string_array.c
    ../../ocre/util/unique_random_id.c
)

# The client implements the same API, and it is the one that the shell uses. So here, all the functions in the headers of
# the API get another name: ocre_container_start() is ocre_process_container_start().
foreach(header library context container)
    set(header ${CMAKE_CURRENT_LIST_DIR}/../../ocre/include/ocre/${header}.h)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${header})
    file(READ ${header} content)
    string(REGEX MATCHALL "ocre_[a-z0-9_]+\\(" functions "${content}")
    list(APPEND OCRE_API_FUNCTIONS ${functions})
endforeach()

list(REMOVE_DUPLICATES OCRE_API_FUNCTIONS)
list(TRANSFORM OCRE_API_FUNCTIONS REPLACE "ocre_(.+)\\(" "ocre_\\1=ocre_process_\\1")

target_compile_definitions(OcreContainerProcess PRIVATE ${OCRE_API_FUNCTIONS})

target_include_directories(OcreContainerProcess
    PUBLIC
    ../../ocre/include
    ../../runtime/include
)

target_link_libraries(OcreContainerProcess
    PRIVATE
    OcreRuntimeWamr
    PUBLIC
    OcreCommon
    OcreIpc
    OcrePlatform
    uthash
    Threads::Threads
)

# Implementation of the Ocre Library API without a daemon. Do not mix with OcreCore.
add_library(OcreDaemonless
    connection.c
    ../daemon/client/client.c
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

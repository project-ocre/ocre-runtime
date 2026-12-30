# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

set(THREADS_PREFER_PTHREAD_FLAG TRUE)
find_package(Threads)

# The output of the containers
add_library(OcreOutput STATIC
    output.c
)

target_include_directories(OcreOutput PRIVATE
    ../../ocre/include
    ../../runtime/include
)

target_link_libraries(OcreOutput PRIVATE OcreCommon OcrePlatform)

# The process of a container has the Ocre Library. It is built again here, from the same files, with other names for its
# functions (below).
get_target_property(core_sources OcreCore SOURCES)
get_target_property(core_directory OcreCore SOURCE_DIR)

foreach(source ${core_sources})
    cmake_path(ABSOLUTE_PATH source BASE_DIRECTORY ${core_directory})
    list(APPEND OCRE_CORE_SOURCES ${source})
endforeach()

# What serves the requests for the containers, for the daemon and for the program without one. The process of a container
# has the library, and its supervisor has the server of the control socket.
add_library(OcreContainerProcess STATIC
    local.c
    process.c
    shared_heap.c
    store.c
    supervisor.c
    ../daemon/ocred/server.c
    ../../platform/linux/process_name.c
    ${OCRE_CORE_SOURCES}
    ../../ocre/image_download.c
    ../../ocre/image_pull.c
    ../../ocre/registry/client.c
    ../../ocre/registry/login.c
    ../../ocre/registry/settings.c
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
    OcreOci
    OcreOutput
    OcrePlatformDownload
    OcreRuntimeWamr
    OcreUtil
    OcreVfs
    PUBLIC
    OcreCommon
    OcreIpc
    OcrePlatform
    uthash
    Threads::Threads
)

# The images that were chosen for this build
if(OCRE_IMAGES)
    add_dependencies(OcreContainerProcess ${OCRE_IMAGES})
endif()

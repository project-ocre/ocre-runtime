# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

add_subdirectory(../../ipc "ocre-ipc")

# A request comes from the same firmware, and has to fit in the memory of a small device
target_compile_definitions(OcreIpc PUBLIC OCRE_IPC_REQUEST_MAX=4096)
target_link_libraries(OcreIpc PRIVATE zephyr_interface)
add_dependencies(OcreIpc zephyr_generated_headers)

# What runs the containers for the commands
add_library(OcreServer
    server.c
    ../common/execute.c
    ../monolithic/server.c
)

target_include_directories(OcreServer
    PRIVATE
    include
)

target_link_libraries(OcreServer
    PRIVATE
    zephyr_interface
    OcreCore
    OcreIpc
    OcrePlatform
    OcrePull
)

add_dependencies(OcreServer zephyr_generated_headers)

# The remote control
if(CONFIG_OCRE_REMOTE)
    target_sources(OcreIpc
        PRIVATE
        ../../ipc/address.c
        ../../ipc/channel.c
        ../../ipc/key.c
        ../../ipc/tcp.c
    )

    target_compile_definitions(OcreIpc
        PUBLIC
        OCRE_IPC_STREAM_WINDOW=2048
        OCRE_IPC_STREAM_CHUNK=1024
    )

    target_sources(OcreServer
        PRIVATE
        ../common/bridge.c
        ../monolithic/remote.c
    )
endif()

# The command for the shell of Zephyr. It is a part of the library that the application links to for the command line,
# and has the client library.
target_sources(OcreShell
    PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/shell.c
    ${CMAKE_CURRENT_LIST_DIR}/connection.c
    ${CMAKE_CURRENT_LIST_DIR}/../daemon/client/client.c
)

# The client has the same functions as the Ocre Library, and both are in the firmware. So in the client and in the
# commands, ocre_container_start() is ocre_client_container_start().
foreach(header library context container)
    set(header ${CMAKE_CURRENT_LIST_DIR}/../../ocre/include/ocre/${header}.h)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${header})
    file(READ ${header} content)
    # Only the declarations: a comment can also have the name of a function that the client does not have
    string(REGEX MATCHALL "\n[a-z][^\n(]*[ *]ocre_[a-z0-9_]+\\(" functions "${content}")
    list(APPEND api_functions ${functions})
endforeach()

list(REMOVE_DUPLICATES api_functions)
list(TRANSFORM api_functions REPLACE "^.*[ *]ocre_(.+)\\(" "ocre_\\1=ocre_client_\\1")
target_compile_definitions(OcreShell PRIVATE ${api_functions})

target_include_directories(OcreShell
    PUBLIC
    include
)

target_link_libraries(OcreShell
    PRIVATE
    OcreIpc
    OcrePlatform
    uthash
    PUBLIC
    OcreServer
)

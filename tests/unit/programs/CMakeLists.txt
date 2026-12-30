# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

ocre_add_unit_test(user_directory
    SOURCES
        user_directory.c
        ../../../src/programs/daemonless/user_directory.c
    WRAP getpwuid
)

target_include_directories(test_user_directory PRIVATE
    ../../../src/programs/daemonless
)

target_compile_definitions(test_user_directory PRIVATE
    UID_MAP_FILE="uid_map"
)

ocre_add_unit_test(store
    SOURCES
        store.c
        ../../../src/programs/common/store.c
    LIBRARIES OcreTestLibrary OcrePlatform
    WRAP fsync
)

target_include_directories(test_store PRIVATE
    ../../../src/programs/common
)

# Its connection to the containers is a fake
ocre_add_unit_test(client_error
    SOURCES
        client_error.c
        ../../../src/programs/daemon/client/client.c
        ../../../src/ocre/container_config.c
        ../../../src/ocre/util/string_array.c
    LIBRARIES OcreIpc OcreCommon OcrePlatform uthash
)

target_include_directories(test_client_error PRIVATE
    ../../../src/ocre/include
    ../../../src/runtime/include
)

# What the Ocre Library does in the process of a container is a fake
ocre_add_unit_test(process
    SOURCES
        process.c
        ../../../src/programs/common/process.c
        ../../../src/platform/linux/process_name.c
        ../../../src/ocre/util/string_array.c
    LIBRARIES OcreIpc OcreCommon OcrePlatform
    WRAP fork pipe2 syscall opendir
)

target_include_directories(test_process PRIVATE
    ../../../src/ocre/include
    ../../../src/runtime/include
)

# What ocred does on NuttX, with the logs in RAM as there
ocre_add_unit_test(execute
    SOURCES
        execute.c
        ../ocre/fake_stream.c
        ../../../src/ocre/container.c
        ../../../src/programs/common/execute.c
    LIBRARIES OcreTestOci OcreTestLibrary OcreIpc OcrePlatform uthash
)

target_include_directories(test_execute PRIVATE
    ../../../src/programs/common
    ../ocre
)

target_compile_definitions(test_execute PRIVATE
    CONFIG_OCRE_CONTAINER_LOG_IN_RAM
    CONFIG_OCRE_CONTAINER_LOG_SIZE=512
    CONFIG_OCRE_CONTAINER_INPUT
)

# The files are small, so that the tests fill them quickly
ocre_add_unit_test(output
    SOURCES
        output.c
        ../../../src/programs/common/output.c
    LIBRARIES OcreCommon OcrePlatform
    WRAP writev rename pread
)

target_include_directories(test_output PRIVATE
    ../../../src/ocre/include
    ../../../src/runtime/include
)

target_compile_definitions(test_output PRIVATE
    CONFIG_OCRE_CONTAINER_LOG_SIZE=32768
)

ocre_add_unit_test(shared_heap
    SOURCES
        shared_heap.c
        ../../../src/programs/common/shared_heap.c
    LIBRARIES OcreTestLibrary
)

# The test is the client and the server
ocre_add_unit_test(bridge
    SOURCES
        bridge.c
        ../../../src/programs/common/bridge.c
    LIBRARIES OcreRemote OcrePlatformTls OcrePlatform
    WRAP getpeername
)

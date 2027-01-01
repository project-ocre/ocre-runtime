# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# The Ocre Library always registers the WAMR runtime. Replace it by a fake, so the tests control what the containers do.
add_library(OcreRuntimeWamr STATIC
    fake_runtime.c
)

target_include_directories(OcreRuntimeWamr PUBLIC
    .
    ../../../src/runtime/wamr-wasip1/include
)

target_link_libraries(OcreRuntimeWamr PUBLIC
    OcreRuntime
    OcreVfs
    Threads::Threads
)

add_subdirectory(../../../src/ocre OcreCore)

add_library(OcreTestLibrary STATIC
    ocre_fixture.c
)

target_link_libraries(OcreTestLibrary PUBLIC
    OcreCore
    OcreRuntimeWamr
    OcreTestCommon
)

ocre_add_unit_test(library
    SOURCES library.c
    LIBRARIES OcreTestLibrary OcrePlatform
    WRAP ocre_platform_lock_directory
)

target_include_directories(test_library PRIVATE
    ../../../src/ocre
)

ocre_add_unit_test(context
    SOURCES context.c
    LIBRARIES OcreTestLibrary
    WRAP ocre_util_rm_rf ocre_platform_random pthread_mutex_init pthread_cond_init sem_init pthread_mutex_destroy pthread_cond_destroy
    sem_destroy mkdir
)

target_include_directories(test_context PRIVATE
    ../../../src/ocre
)

ocre_add_unit_test(container
    SOURCES container.c
    LIBRARIES OcreTestLibrary
    WRAP pthread_create pthread_join pthread_cond_wait pthread_mutex_unlock
)

ocre_add_unit_test(container_files
    SOURCES container_files.c
    LIBRARIES OcreTestOci OcreTestLibrary
    WRAP ocre_platform_rename_new readdir
)

ocre_add_unit_test(error
    SOURCES error.c
    LIBRARIES OcreTestLibrary
    WRAP pthread_create
)

# This one controls the time
ocre_add_unit_test(container_restart
    SOURCES container_restart.c
    LIBRARIES OcreTestLibrary
    WRAP clock_gettime pthread_cond_timedwait pthread_create pthread_join
)

# Containers that survive a reset. These two files replace the ones of the library.
ocre_add_unit_test(keep_containers
    SOURCES keep_containers.c ../../../src/ocre/context.c ../../../src/ocre/ocre.c
    LIBRARIES OcreTestLibrary OcrePlatform uthash
    WRAP fsync pthread_cond_wait pthread_cond_timedwait
)

target_include_directories(test_keep_containers PRIVATE
    ../../../src/ocre
)

target_compile_definitions(test_keep_containers PRIVATE
    CONFIG_OCRE_KEEP_CONTAINERS
)

# The logs and attach in the firmware. This container.c replaces the one of the library.
ocre_add_unit_test(container_log
    SOURCES container_log.c fake_stream.c ../../../src/ocre/container.c
    LIBRARIES OcreTestLibrary OcrePlatform uthash OcreVfs
    WRAP write usleep clock_gettime pthread_create pthread_cond_wait ocre_platform_local_pipe
)

target_include_directories(test_container_log PRIVATE
    ../../../src/ocre
)

target_compile_definitions(test_container_log PRIVATE
    CONFIG_OCRE_CONTAINER_LOG_IN_RAM
    CONFIG_OCRE_CONTAINER_LOG_SIZE=512
    CONFIG_OCRE_CONTAINER_INPUT
)

# The input of a container that is not detached, as on Zephyr
ocre_add_unit_test(container_input
    SOURCES container_input.c fake_stream.c ../../../src/ocre/container.c
    LIBRARIES OcreTestLibrary OcrePlatform uthash OcreVfs
    WRAP write clock_gettime pthread_cond_timedwait
)

target_include_directories(test_container_input PRIVATE
    ../../../src/ocre
)

target_compile_definitions(test_container_input PRIVATE
    CONFIG_OCRE_CONTAINER_LOG_IN_RAM
    CONFIG_OCRE_CONTAINER_LOG_SIZE=512
)

ocre_add_unit_test(storage
    SOURCES storage.c
    LIBRARIES OcreTestLibrary
)

ocre_add_unit_test(pull
    SOURCES pull.c
    LIBRARIES OcrePull OcreTestOci OcreTestLibrary
    WRAP ocre_platform_downloads_open
)

ocre_add_unit_test(registry
    SOURCES registry.c fake_registry.c
    LIBRARIES OcrePull OcreTestOci OcreTestLibrary
    WRAP sleep fsync pthread_mutex_lock ocre_platform_download ocre_platform_downloads_open
)

ocre_add_unit_test(images
    SOURCES images.c
    LIBRARIES OcreTestOci OcreTestLibrary
    WRAP ocre_platform_ecdsa_verify
)

# These are not a part of the public interface
ocre_add_unit_test(util
    SOURCES util.c
    LIBRARIES OcreTestLibrary
    WRAP mkdir rmdir fdopendir closedir fstatat unlinkat renameat
)

target_include_directories(test_util PRIVATE
    ../../../src/ocre
)

ocre_add_unit_test(container_config
    SOURCES container_config.c
    LIBRARIES OcreTestLibrary
)

target_include_directories(test_container_config PRIVATE
    ../../../src/ocre
)

ocre_add_unit_test(container_store
    SOURCES container_store.c
    LIBRARIES OcreTestLibrary
    WRAP fsync readdir rename
)

target_include_directories(test_container_store PRIVATE
    ../../../src/ocre
)

ocre_add_unit_test(log_buffer
    SOURCES log_buffer.c
    LIBRARIES OcreTestLibrary
)

target_include_directories(test_log_buffer PRIVATE
    ../../../src/ocre
)

ocre_add_unit_test(detach_keys
    SOURCES detach_keys.c
    LIBRARIES OcreTestLibrary
)

target_include_directories(test_detach_keys PRIVATE
    ../../../src/ocre
)

ocre_add_unit_test(line
    SOURCES line.c
    LIBRARIES OcreTestLibrary
)

target_include_directories(test_line PRIVATE
    ../../../src/ocre
)

ocre_add_unit_test(restart
    SOURCES restart.c
    LIBRARIES OcreTestLibrary
)

target_include_directories(test_restart PRIVATE
    ../../../src/ocre
)

add_subdirectory(oci)

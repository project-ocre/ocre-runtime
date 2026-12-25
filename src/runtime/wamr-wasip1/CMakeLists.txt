# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

add_library(OcreRuntimeWamr)

target_sources(OcreRuntimeWamr
    PRIVATE
    wamr.c
)

target_include_directories(OcreRuntimeWamr
    PUBLIC
    include
    PRIVATE
    ../../ocre/include
)

target_link_libraries(OcreRuntimeWamr
    PRIVATE
    OcreRuntime
    OcrePlatform
    OcreRuntimeAPI
    vmlib
)

# Virtual files. On Zephyr they are optional.
if(TARGET OcreVfs)
    target_sources(OcreRuntimeWamr
        PRIVATE
        wasi_vfs.c
    )

    target_link_libraries(OcreRuntimeWamr
        PRIVATE
        OcreVfs
    )

    # It uses internal parts of WAMR, so it needs the same options

    get_target_property(WAMR_SOURCE_DIR vmlib SOURCE_DIR)
    get_property(WAMR_DEFINITIONS DIRECTORY ${WAMR_SOURCE_DIR} PROPERTY COMPILE_DEFINITIONS)

    set_source_files_properties(wasi_vfs.c PROPERTIES
        COMPILE_DEFINITIONS "${WAMR_DEFINITIONS}"
        INCLUDE_DIRECTORIES "$<TARGET_PROPERTY:vmlib,INCLUDE_DIRECTORIES>;${CMAKE_CURRENT_LIST_DIR}/../../../wasm-micro-runtime/core/iwasm/libraries/libc-wasi"
    )
endif()

add_subdirectory(ocre_api)

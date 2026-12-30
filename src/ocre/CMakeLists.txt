# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Small functions for the library, for the images, and for the programs that build the library with other names
add_library(OcreUtil
    sha256/sha256.c
    util/base64.c
    util/detach_keys.c
    util/directory.c
    util/file.c
    util/line.c
    util/names.c
    util/rm_rf.c
    util/string_array.c
    util/unique_random_id.c
)

target_link_libraries(OcreUtil
    PRIVATE
    OcrePlatform
    PUBLIC
    OcreCommon
)

add_library(OcreCore)

target_sources(OcreCore
    PRIVATE
    container.c
    container_config.c
    container_directory.c
    container_files.c
    container_image.c
    container_store.c
    context.c
    image.c
    log_buffer.c
    ocre.c
    restart.c
    volume.c
)

target_link_libraries(OcreCore
    PRIVATE
    uthash
    OcrePlatform
    OcreRuntimeWamr
    OcreOci
    OcreUtil
    PUBLIC
    OcreRuntime
    OcreCommon
)

target_include_directories(OcreCore
    PUBLIC
    include
)

# Separate, because it needs libcurl or the HTTP client of Zephyr. The Ocre Library alone does not.
if(NOT CONFIG_OCRE OR CONFIG_OCRE_DOWNLOAD)
    add_library(OcrePull
        pull.c
        image_download.c
        image_pull.c
        registry/client.c
        registry/login.c
        registry/settings.c
    )

    target_link_libraries(OcrePull
        PRIVATE
        OcrePlatform
        OcrePlatformDownload
        OcreOci
        OcreUtil
        PUBLIC
        OcreCore
    )
endif()

add_subdirectory(oci)

include (../../cmake/state_information.cmake)

if(OCRE_IMAGES)
    add_dependencies(OcreCore ${OCRE_IMAGES})

    # Also for the programs, which do not use this library
    set(OCRE_IMAGES ${OCRE_IMAGES} PARENT_SCOPE)
endif()

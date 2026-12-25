# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

add_library(OcreCore)

target_sources(OcreCore
    PRIVATE
    container.c
    container_config.c
    container_directory.c
    container_store.c
    context.c
    image.c
    log_buffer.c
    ocre.c
    restart.c
    sha256/sha256.c
    util/detach_keys.c
    util/directory.c
    util/line.c
    util/names.c
    util/rm_rf.c
    util/sha256_file.c
    util/string_array.c
    util/unique_random_id.c
    volume.c
)

target_link_libraries(OcreCore
    PRIVATE
    uthash
    OcrePlatform
    OcreRuntimeWamr
    PUBLIC
    OcreRuntime
    OcreCommon
)

target_include_directories(OcreCore
    PRIVATE
    ${CMAKE_CURRENT_BINARY_DIR}/include
    PUBLIC
    include
)

# Separate, because it needs libcurl or the HTTP client of Zephyr. The Ocre Library alone does not.
if(NOT CONFIG_OCRE OR CONFIG_OCRE_DOWNLOAD)
    add_library(OcrePull
        pull.c
        image_pull.c
    )

    target_link_libraries(OcrePull
        PRIVATE
        OcrePlatform
        OcrePlatformDownload
        PUBLIC
        OcreCore
    )
endif()

include (../../cmake/state_information.cmake)

if(OCRE_IMAGES)
    add_dependencies(OcreCore ${OCRE_IMAGES})

    # Also for the programs, which do not use this library
    set(OCRE_IMAGES ${OCRE_IMAGES} PARENT_SCOPE)
endif()

install(TARGETS OcreCore DESTINATION lib)
install(FILES include/ocre/container.h DESTINATION include/ocre)
install(FILES include/ocre/library.h DESTINATION include/ocre)
install(FILES include/ocre/context.h DESTINATION include/ocre)
install(FILES include/ocre/ocre.h DESTINATION include/ocre)

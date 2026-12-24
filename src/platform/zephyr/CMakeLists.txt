# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

add_library(OcrePlatform)

target_sources(OcrePlatform
    PRIVATE
    memory.c
    ../posix/file_alloc_read.c
    lstat.c
    lock.c
    random.c
    writer.c
)

add_subdirectory(.. OcrePlatformBase)

target_include_directories(OcrePlatform
    PUBLIC
    include
)

target_link_libraries(OcrePlatform
    PRIVATE
    zephyr_interface
    OcrePlatformBase
)

# Ensure generated headers are ready before compiling
add_dependencies(OcrePlatform zephyr_generated_headers)

# Separate, because only the shell needs it, and enables the HTTP client of Zephyr
if(CONFIG_OCRE_SHELL)
    add_library(OcrePlatformDownload)

    target_sources(OcrePlatformDownload
        PRIVATE
        download.c
    )

    target_link_libraries(OcrePlatformDownload
        PUBLIC
        OcrePlatformBase
        PRIVATE
        zephyr_interface
    )

    add_dependencies(OcrePlatformDownload zephyr_generated_headers)
endif()

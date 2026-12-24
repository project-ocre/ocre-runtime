# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# All the implementations of ocre_platform_load_file() have to behave in the same way. The Zephyr platform uses file_alloc_read.c.
foreach(implementation file_mmap file_alloc_read file_alloc_fread)
    ocre_add_unit_test(${implementation}
        SOURCES
            platform.c
            ../../../src/platform/posix/${implementation}.c
            ../../../src/platform/posix/memory.c
            ../../../src/platform/posix/lstat.c
            ../../../src/platform/posix/random.c
            ../../../src/platform/posix/log.c
    )

    target_include_directories(test_${implementation} PRIVATE
        ../../../src/platform/include
        ../../../src/platform/posix/include
    )
endforeach()

ocre_add_unit_test(download
    SOURCES
        download.c
    LIBRARIES
        OcrePlatformDownload
)

ocre_add_unit_test(download_zephyr
    SOURCES
        download_zephyr.c
        zephyr/fake_http.c
        ../../../src/platform/zephyr/download.c
)

target_include_directories(test_download_zephyr PRIVATE
    zephyr
    ../../../src/platform/include
)

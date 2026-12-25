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

# The same, and also https
ocre_add_unit_test(download_zephyr_https
    SOURCES
        download_zephyr.c
        zephyr/fake_http.c
        zephyr/fake_tls.c
        ../../../src/platform/zephyr/download.c
    WRAP
        clock_gettime
)

target_compile_definitions(test_download_zephyr_https PRIVATE
    CONFIG_CSPRNG_ENABLED=1
    CONFIG_OCRE_DOWNLOAD_HTTPS=1
    CONFIG_OCRE_DOWNLOAD_HTTPS_SEC_TAG=3151
)

foreach(test download_zephyr download_zephyr_https)
    target_include_directories(test_${test} PRIVATE
        zephyr
        ../../../src/platform/include
    )
endforeach()

# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# All the implementations of ocre_platform_load_file() have to behave in the same way. The Zephyr and NuttX platforms use
# file_alloc_read.c, and file_alloc_fread.c is an alternative that no platform uses.
foreach(implementation file_mmap file_alloc_read file_alloc_fread)
    ocre_add_unit_test(${implementation}
        SOURCES
            platform.c
            ../../../src/platform/posix/${implementation}.c
            ../../../src/platform/posix/memory.c
            ../../../src/platform/posix/free_space.c
            ../../../src/platform/posix/lstat.c
            ../../../src/platform/posix/rename_new.c
            ../../../src/platform/posix/reserve_space.c
            ../../../src/platform/posix/random.c
            ../../../src/platform/posix/log.c
        WRAP
            read
            fallocate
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
        OcreCommon
    WRAP
        fsync
        curl_easy_perform
        curl_easy_setopt
        curl_global_init
)

ocre_add_unit_test(download_zephyr
    SOURCES
        download_zephyr.c
        zephyr/fake_http.c
        ../../../src/platform/zephyr/download.c
    LIBRARIES
        OcreCommon
    WRAP
        clock_gettime
        getaddrinfo
        poll
        socket
)

# The same, and also https
ocre_add_unit_test(download_zephyr_https
    SOURCES
        download_zephyr.c
        zephyr/fake_http.c
        zephyr/fake_tls.c
        ../../../src/platform/zephyr/download.c
    LIBRARIES
        OcreCommon
    WRAP
        clock_gettime
        getaddrinfo
        socket
)

target_compile_definitions(test_download_zephyr_https PRIVATE
    CONFIG_CSPRNG_ENABLED=1
    CONFIG_OCRE_DOWNLOAD_HTTPS=1
    CONFIG_OCRE_DOWNLOAD_HTTPS_SEC_TAG=3151
)

# The proxy of NuttX and Zephyr
ocre_add_unit_test(terminal_signals
    SOURCES
        terminal_signals.c
        ../../../src/platform/posix/terminal.c
)

target_include_directories(test_terminal_signals PRIVATE
    ../../../src/platform/include
    ../../../src/platform/posix/include
)

ocre_add_unit_test(proxy
    SOURCES
        proxy.c
    LIBRARIES
        OcreCommon
)

target_include_directories(test_proxy PRIVATE
    ../../../src/platform/include
)

# The lock of the working directory on Zephyr, which is a list in memory
ocre_add_unit_test(lock_zephyr
    SOURCES
        lock_zephyr.c
        ../../../src/platform/zephyr/lock.c
        ../../../src/platform/zephyr/path.c
)

foreach(test download_zephyr download_zephyr_https lock_zephyr)
    target_include_directories(test_${test} PRIVATE
        zephyr
        ../../../src/platform/include
    )
endforeach()

# The random numbers of the driver "random". On NuttX and Zephyr, they depend on the options of the system, so there is
# one program for each case.
ocre_add_unit_test(random_try
    SOURCES
        random_try.c
        ../../../src/platform/posix/random_try.c
    WRAP
        getrandom
        open
        read
)

target_include_directories(test_random_try PRIVATE
    ../../../src/platform/include
)

function(ocre_add_random_test_nuttx name)
    ocre_add_unit_test(random_try_nuttx_${name}
        SOURCES
            random_try_nuttx.c
            ../../../src/platform/nuttx/random_try.c
            ../../../src/platform/posix/random.c
        WRAP
            getrandom
    )

    target_include_directories(test_random_try_nuttx_${name} PRIVATE
        ../../../src/platform/include
        ../../../src/platform/posix/include
    )

    target_compile_definitions(test_random_try_nuttx_${name} PRIVATE ${ARGN})
endfunction()

ocre_add_random_test_nuttx(random CONFIG_DEV_RANDOM CONFIG_DEV_URANDOM_XORSHIFT128 SECURE_FLAGS=GRND_RANDOM)
ocre_add_random_test_nuttx(arch CONFIG_DEV_URANDOM_ARCH SECURE_FLAGS=0)
ocre_add_random_test_nuttx(seed CONFIG_DEV_URANDOM_RANDOM_POOL CONFIG_BOARD_INITRNGSEED SECURE_FLAGS=0)
ocre_add_random_test_nuttx(pool CONFIG_DEV_URANDOM_RANDOM_POOL)
ocre_add_random_test_nuttx(calculated CONFIG_DEV_URANDOM_XORSHIFT128)
ocre_add_random_test_nuttx(test CONFIG_DEV_URANDOM_XORSHIFT128 CONFIG_OCRE_VFS_RANDOM_TEST SECURE_FLAGS=0)

function(ocre_add_random_test_zephyr name)
    ocre_add_unit_test(random_try_zephyr_${name}
        SOURCES
            random_try_zephyr.c
            ../../../src/platform/zephyr/random_try.c
    )

    target_include_directories(test_random_try_zephyr_${name} PRIVATE
        zephyr
        ../../../src/platform/include
    )

    target_compile_definitions(test_random_try_zephyr_${name} PRIVATE ${ARGN})
endfunction()

ocre_add_random_test_zephyr(hardware CONFIG_CSPRNG_ENABLED SECURE_RESULT=0 SECURE_CONTENT="sss-")
ocre_add_random_test_zephyr(simulator CONFIG_CSPRNG_ENABLED CONFIG_FAKE_ENTROPY_NATIVE_SIM
    SECURE_RESULT=-ENOTSUP SECURE_CONTENT="ppp-")
ocre_add_random_test_zephyr(timer CONFIG_TEST_CSPRNG_GENERATOR SECURE_RESULT=-ENOTSUP SECURE_CONTENT="ppp-")
ocre_add_random_test_zephyr(test CONFIG_OCRE_VFS_RANDOM_TEST SECURE_RESULT=0 SECURE_CONTENT="ppp-")

# For a firmware without encryption
ocre_add_unit_test(tls_none
    SOURCES
        tls_none.c
        ../../../src/platform/common/tls_none.c
)

target_include_directories(test_tls_none PRIVATE
    ../../../src/platform/include
)

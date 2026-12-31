# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

add_subdirectory(../../../src/vfs OcreVfs)

# A thread that waits looks again by itself after this time. With one second, a test would not see that nothing woke
# it up: it would only be slower. With one hour, the test does not end, and its time limit says it.
target_compile_definitions(OcreVfs PRIVATE
    OCRE_VFS_MAX_WAIT=3600000000000
)

add_library(OcreTestVfs STATIC
    mounted.c
)

target_include_directories(OcreTestVfs PUBLIC
    .
)

target_link_libraries(OcreTestVfs PUBLIC
    OcreVfs
    OcreTestCommon
)

ocre_add_unit_test(vfs
    SOURCES vfs.c
    LIBRARIES OcreTestVfs OcrePlatform
    WRAP pthread_mutex_init pthread_cond_init pthread_condattr_init
)

ocre_add_unit_test(vfs_protocols
    SOURCES protocols.c
    LIBRARIES OcreTestVfs OcrePlatform
)

ocre_add_unit_test(vfs_watch
    SOURCES watch.c
    LIBRARIES OcreTestVfs OcrePlatform
    WRAP poll eventfd pthread_create
)

ocre_add_unit_test(vfs_null
    SOURCES null.c
    LIBRARIES OcreTestVfs OcrePlatform
)

ocre_add_unit_test(vfs_image
    SOURCES image.c
    LIBRARIES OcreTestVfs OcrePlatform
)

ocre_add_unit_test(vfs_random
    SOURCES random.c
    LIBRARIES OcreTestVfs OcrePlatform
)

ocre_add_unit_test(vfs_timer
    SOURCES timer.c
    LIBRARIES OcreTestVfs OcrePlatform
    WRAP clock_gettime ocre_platform_clock_delay
)

ocre_add_unit_test(vfs_timerfd
    SOURCES timerfd.c
    LIBRARIES OcreTestVfs OcrePlatform
    WRAP clock_gettime ocre_platform_clock_delay
)

# The same for a system whose containers do not know the date, as Zephyr. This driver replaces the one of the library.
ocre_add_unit_test(vfs_timerfd_without_date
    SOURCES
        timerfd.c
        ../../../src/vfs/drivers/timer.c
    LIBRARIES OcreTestVfs OcrePlatform
    WRAP clock_gettime ocre_platform_clock_delay
)

target_compile_definitions(test_vfs_timerfd_without_date PRIVATE
    OCRE_PLATFORM_CONTAINER_WITHOUT_DATE=1
)

ocre_add_unit_test(vfs_net
    SOURCES net.c
    LIBRARIES OcreTestVfs OcrePlatform
    WRAP getaddrinfo socket setsockopt bind accept4 connect send sendto pthread_create
)

ocre_add_unit_test(vfs_bind
    SOURCES bind.c
    LIBRARIES OcreTestVfs OcrePlatform
    WRAP openat fstat lseek fsync
)

ocre_add_unit_test(vfs_messages
    SOURCES messages.c
    LIBRARIES OcreTestVfs OcrePlatform
)

# The same with the messages in memory, as on Zephyr and NuttX. These functions replace the ones of the library.
ocre_add_unit_test(vfs_messages_memory
    SOURCES
        messages.c
        ../../../src/vfs/drivers/messages_memory.c
    LIBRARIES OcreTestVfs OcrePlatform
)

target_compile_definitions(test_vfs_messages_memory PRIVATE
    MESSAGES_IN_MEMORY
)

ocre_add_unit_test(vfs_stream
    SOURCES stream.c
    LIBRARIES OcreTestVfs OcrePlatform
)

# In memory, as before
ocre_add_unit_test(vfs_stream_memory
    SOURCES
        stream.c
        ../../../src/vfs/drivers/stream_memory.c
    LIBRARIES OcreTestVfs OcrePlatform
)

target_compile_definitions(test_vfs_stream_memory PRIVATE
    STREAM_IN_MEMORY
)

ocre_add_unit_test(vfs_pipe
    SOURCES pipe.c
    LIBRARIES OcreTestVfs OcrePlatform
    WRAP fchmod poll
)

ocre_add_unit_test(vfs_pipe_memory
    SOURCES
        pipe.c
        ../../../src/vfs/drivers/stream_memory.c
    LIBRARIES OcreTestVfs OcrePlatform
)

target_compile_definitions(test_vfs_pipe_memory PRIVATE
    PIPE_IN_MEMORY
)

# The drivers for the hardware, as on the other systems. What is in the test replaces the driver of the library. The
# first one is with the platform code for Zephyr, and the functions of Zephyr that it needs.

ocre_add_unit_test(vfs_gpio
    SOURCES
        gpio.c
        zephyr/fake_gpio.c
        ../../../src/vfs/drivers/gpio.c
        ../../../src/platform/zephyr/gpio.c
    LIBRARIES OcreTestVfs OcrePlatform
)

target_include_directories(test_vfs_gpio PRIVATE
    zephyr
)

# The same driver, as on the systems with a file descriptor for each pin
ocre_add_unit_test(vfs_gpio_descriptor
    SOURCES
        gpio_descriptor.c
        ../../../src/vfs/drivers/gpio.c
    LIBRARIES OcreTestVfs OcrePlatform
)

ocre_add_unit_test(vfs_mmio
    SOURCES
        mmio.c
        ../../../src/vfs/drivers/mmio.c
    LIBRARIES OcreTestVfs OcrePlatform
)

# Variables, because the addresses of the test are only known when it runs
target_compile_options(test_vfs_mmio PRIVATE
    "SHELL:-include ${CMAKE_CURRENT_LIST_DIR}/mmio_range.h"
)

# The same drivers with the platform code for Linux. The devices are files in the directory of the test.
foreach(driver gpio mmio)
    ocre_add_unit_test(vfs_${driver}_linux
        SOURCES
            ${driver}_linux.c
            ../../../src/vfs/drivers/${driver}.c
            ../../../src/platform/linux/${driver}.c
        LIBRARIES OcreTestVfs OcrePlatform
    )

    target_compile_definitions(test_vfs_${driver}_linux PRIVATE
        CONFIG_OCRE_VFS_CONFLICT=1
        CONFIG_OCRE_VFS_GPIO_NAME_OPTIONS=1
        CONFIG_OCRE_VFS_MMIO_MAP=1
        OCRE_LINUX_DEV="${driver}-dev"
        OCRE_LINUX_UIO="${driver}-uio"
    )
endforeach()

# The kernel is a fake
target_link_options(test_vfs_gpio_linux PRIVATE -Wl,--wrap=ioctl -Wl,--wrap=open)

# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

add_library(OcreVfs)

target_sources(OcreVfs
    PRIVATE
    vfs.c
    watch.c
    drivers/image.c
    drivers/null.c
    drivers/timer.c
)

if(NOT ZEPHYR_BASE OR CONFIG_OCRE_VFS_RANDOM)
    target_sources(OcreVfs
        PRIVATE
        drivers/random.c
    )
endif()

# All three drivers are in this file
if(NOT ZEPHYR_BASE OR CONFIG_OCRE_VFS_TCP_CLIENT OR CONFIG_OCRE_VFS_TCP_SERVER OR CONFIG_OCRE_VFS_NET)
    target_sources(OcreVfs
        PRIVATE
        drivers/net.c
    )
endif()

if(NOT ZEPHYR_BASE OR CONFIG_OCRE_VFS_BIND)
    target_sources(OcreVfs
        PRIVATE
        drivers/bind.c
    )
endif()

if(NOT ZEPHYR_BASE OR CONFIG_OCRE_VFS_MESSAGES OR CONFIG_OCRE_VFS_STREAM OR CONFIG_OCRE_VFS_PIPE)
    target_sources(OcreVfs
        PRIVATE
        drivers/bus.c
    )
endif()

if(NOT ZEPHYR_BASE OR CONFIG_OCRE_VFS_MESSAGES)
    target_sources(OcreVfs
        PRIVATE
        drivers/messages.c
    )

    if(ZEPHYR_BASE)
        target_sources(OcreVfs
            PRIVATE
            drivers/messages_memory.c
        )
    else()
        target_sources(OcreVfs
            PRIVATE
            ../platform/posix/vfs/bus_directory.c
            ../platform/posix/vfs/messages.c
        )
    endif()
endif()

# Both drivers are in these files
if(NOT ZEPHYR_BASE OR CONFIG_OCRE_VFS_STREAM OR CONFIG_OCRE_VFS_PIPE)
    target_sources(OcreVfs
        PRIVATE
        drivers/stream.c
    )

    if(ZEPHYR_BASE)
        target_sources(OcreVfs
            PRIVATE
            drivers/stream_memory.c
        )
    else()
        target_sources(OcreVfs
            PRIVATE
            ../platform/posix/vfs/stream.c
        )
    endif()
endif()

if(ZEPHYR_BASE)
    if(CONFIG_OCRE_VFS_GPIO)
        target_sources(OcreVfs
            PRIVATE
            drivers/gpio.c
        )
    endif()

    if(CONFIG_OCRE_VFS_MMIO)
        target_sources(OcreVfs
            PRIVATE
            drivers/mmio.c
        )
    endif()
else()
    # Nobody holds the devices of a container that does not run
    target_compile_definitions(OcreVfs PRIVATE CONFIG_OCRE_VFS_CONFLICT=1)
endif()

# The other POSIX systems do not have what these need
if(NOT ZEPHYR_BASE AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    option(OCRE_VFS_GPIO "The driver gpio of the virtual files, for the pins of the board" ON)
    option(OCRE_VFS_MMIO "The driver mmio of the virtual files, for the registers of a device" ON)

    if(OCRE_VFS_GPIO)
        include(CheckSymbolExists)
        check_symbol_exists(GPIO_V2_GET_LINE_IOCTL linux/gpio.h OCRE_HAS_GPIO_V2)
        if(NOT OCRE_HAS_GPIO_V2)
            message(FATAL_ERROR "The driver gpio needs the headers of Linux 5.10 or newer. "
                "To build without it, use -DOCRE_VFS_GPIO=OFF")
        endif()

        target_compile_definitions(OcreVfs PRIVATE CONFIG_OCRE_VFS_GPIO=1)
        # The board only gives a name to the pin, and does not say the rest
        target_compile_definitions(OcreVfs PRIVATE CONFIG_OCRE_VFS_GPIO_NAME_OPTIONS=1)
        target_sources(OcreVfs
            PRIVATE
            drivers/gpio.c
            ../platform/linux/gpio.c
        )
    endif()

    if(OCRE_VFS_MMIO)
        target_compile_definitions(OcreVfs PRIVATE CONFIG_OCRE_VFS_MMIO=1 CONFIG_OCRE_VFS_MMIO_MAP=1)
        target_sources(OcreVfs
            PRIVATE
            drivers/mmio.c
            ../platform/linux/mmio.c
        )
    endif()
endif()

target_link_libraries(OcreVfs
    PRIVATE
    OcrePlatform
    PUBLIC
    OcreCommon
)

target_include_directories(OcreVfs
    PUBLIC
    include
)

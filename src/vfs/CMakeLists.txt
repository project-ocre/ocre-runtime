# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

add_library(OcreVfs)

target_sources(OcreVfs
    PRIVATE
    vfs.c
    watch.c
    drivers/null.c
    drivers/timer.c
)

# All three drivers are in this file
if(NOT ZEPHYR_BASE OR CONFIG_OCRE_VFS_TCP_CLIENT OR CONFIG_OCRE_VFS_TCP_SERVER OR CONFIG_OCRE_VFS_NET)
    target_sources(OcreVfs
        PRIVATE
        drivers/tcp.c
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

if(CONFIG_OCRE_VFS_GPIO)
    target_sources(OcreVfs
        PRIVATE
        drivers/gpio.c
    )
endif()

if(CONFIG_OCRE_VFS_MMIO)
    target_sources(OcreVfs
        PRIVATE
        ../platform/zephyr/vfs/mmio.c
    )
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

install(FILES include/ocre/vfs.h DESTINATION include/ocre)

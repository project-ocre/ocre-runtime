# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

add_library(OcreVfs)

target_sources(OcreVfs
    PRIVATE
    vfs.c
    drivers/null.c
    drivers/timer.c
)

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

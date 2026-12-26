# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# The command for the shell of Zephyr. It is a part of the library that the application links to for the command line.
target_sources(OcreShell
    PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/shell.c
)

target_include_directories(OcreShell
    PUBLIC
    include
)

target_link_libraries(OcreShell
    PRIVATE
    OcrePlatform
    OcrePull
)

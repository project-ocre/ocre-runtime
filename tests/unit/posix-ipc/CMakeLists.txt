# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

set(CMAKE_C_COMPILER /usr/bin/clang)

# These tests decode malformed input, so always run them with the sanitizers
string(APPEND CMAKE_C_FLAGS
    " -fsanitize=address,undefined -fno-sanitize-recover=undefined"
)

project(OcreUnitTestPosixIPC LANGUAGES C)

set(CMAKE_C_STANDARD 99)

add_subdirectory(../../../src/samples/supervisor/posix/ipc OcreIpc)

add_library(Unity STATIC
    ../../Unity/src/unity.c
)

target_include_directories(Unity PUBLIC
    ../../Unity/src
)

add_executable(test_protocol
    protocol.c
)

target_link_libraries(test_protocol
    OcreIpc
    Unity
)

add_custom_target(run-unittests
    COMMAND test_protocol
    DEPENDS test_protocol
)

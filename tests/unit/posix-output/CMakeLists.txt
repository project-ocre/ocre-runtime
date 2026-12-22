# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

set(CMAKE_C_COMPILER /usr/bin/clang)

# These tests decode malformed input, so always run them with the sanitizers
string(APPEND CMAKE_C_FLAGS
    "-fsanitize=address,undefined -fno-sanitize-recover=undefined"
)

project(OcreUnitTestPosixOutput LANGUAGES C)

set(CMAKE_C_STANDARD 99)

add_subdirectory(../../../src/output OcreOutput)

add_library(Unity STATIC
    ../../Unity/src/unity.c
)

target_include_directories(Unity PUBLIC
    ../../Unity/src
)

add_executable(test_output
    output.c
)

target_link_libraries(test_output
    OcreOutput
    Unity
)

add_custom_target(run-unittests
    COMMAND test_output
    DEPENDS test_output
)

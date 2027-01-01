# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

# The coverage reports need another one
if(NOT CMAKE_C_COMPILER)
    set(CMAKE_C_COMPILER /usr/bin/clang)
endif()

# It is only disabled by the coverage reports
set(SANITIZER ON CACHE STRING "Sanitizer for the tests: OFF, ON or thread")
include(../sanitizer.cmake)

project(OcreUnitTests LANGUAGES C)

set(CMAKE_C_STANDARD 99)

set(THREADS_PREFER_PTHREAD_FLAG TRUE)
find_package(Threads REQUIRED)

# Unity and the helpers shared by all the tests

add_library(Unity STATIC
    ../Unity/src/unity.c
)

target_include_directories(Unity PUBLIC
    ../Unity/src
)

# Do not lose the results of the previous tests if one of them crashes or hangs
target_compile_definitions(Unity PUBLIC
    UNITY_USE_FLUSH_STDOUT
)

# Unity only does this by itself if a long has 64 bits
target_compile_definitions(Unity PUBLIC
    UNITY_SUPPORT_64
)

add_library(OcreTestCommon STATIC
    common/capture.c
    common/files.c
    common/http_server.c
    common/worker.c
    common/worker_linux.c
)

target_include_directories(OcreTestCommon PUBLIC
    common
)

# Some tests read files of the repository
target_compile_definitions(OcreTestCommon PRIVATE
    OCRE_TEST_ROOT="${CMAKE_CURRENT_LIST_DIR}/../.."
)

target_link_libraries(OcreTestCommon PUBLIC
    Unity
    Threads::Threads
)

# Which tests also run on the boards, and why the others do not
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS boards.inc)
file(STRINGS boards.inc OCRE_UNIT_TESTS_LISTED REGEX "^UNIT_TEST(_NUTTX|_ZEPHYR|_ONLY_LINUX)?\\(")
list(TRANSFORM OCRE_UNIT_TESTS_LISTED REPLACE "^[A-Z_]+\\(([a-z0-9_]+).*" "\\1")

# Add a test program, and run it as a part of run-unittests
#
# ocre_add_unit_test(NAME SOURCES source... [LIBRARIES library...] [WRAP function...])
#
# WRAP replaces functions of the C library by __wrap_function(), including in the code under test
function(ocre_add_unit_test name)
    cmake_parse_arguments(TEST "" "" "SOURCES;LIBRARIES;WRAP" ${ARGN})

    if(NOT name IN_LIST OCRE_UNIT_TESTS_LISTED)
        message(FATAL_ERROR "Add the unit test '${name}' to tests/unit/boards.inc, so that it also runs on the boards")
    endif()

    add_executable(test_${name}
        ${TEST_SOURCES}
        ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/common/fail_alloc.c
    )

    target_link_libraries(test_${name}
        ${TEST_LIBRARIES}
        OcreTestCommon
        Threads::Threads
    )

    foreach(function malloc calloc realloc strdup ${TEST_WRAP})
        target_link_options(test_${name} PRIVATE -Wl,--wrap=${function})
    endforeach()

    add_custom_command(
        OUTPUT test_${name}.testpass
        COMMAND sh ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../run_test.sh test_${name} . ./test_${name}
        DEPENDS
            test_${name}
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../run_test.sh
        VERBATIM
    )

    # The working directory of each test is its build directory, so each of these needs its own rule
    add_custom_target(run-test_${name}
        DEPENDS test_${name}.testpass
    )

    set_property(GLOBAL APPEND PROPERTY OCRE_UNIT_TESTS run-test_${name})
endfunction()

# Code under test. None of these needs the WebAssembly runtime.

add_subdirectory(../../src/uthash uthash)
add_subdirectory(../../src/common OcreCommon)
add_subdirectory(../../src/platform/posix OcrePlatform)
add_subdirectory(../../src/runtime OcreRuntime)
add_subdirectory(../../src/shell OcreShell)

ocre_add_unit_test(worker
    SOURCES common/worker_test.c
)

add_subdirectory(ocre)
add_subdirectory(shell)
add_subdirectory(platform)
add_subdirectory(posix-ipc)
add_subdirectory(programs)
add_subdirectory(vfs)

get_property(OCRE_UNIT_TESTS GLOBAL PROPERTY OCRE_UNIT_TESTS)

add_custom_target(run-unittests
    COMMAND python3 ${CMAKE_CURRENT_LIST_DIR}/../Unity/auto/unity_test_summary.py ${CMAKE_CURRENT_BINARY_DIR}/ ""
    DEPENDS ${OCRE_UNIT_TESTS}
)

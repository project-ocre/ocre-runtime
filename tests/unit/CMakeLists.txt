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

target_link_libraries(OcreTestCommon
    PUBLIC
    Unity
    Threads::Threads
    PRIVATE
    OcrePlatform
)

# The list of all the tests, with the files and the options that each one needs on all the systems
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS unit_tests.py boards.py)
execute_process(
    COMMAND python3 ${CMAKE_CURRENT_LIST_DIR}/boards.py generate linux ${CMAKE_CURRENT_BINARY_DIR}/generated
    RESULT_VARIABLE OCRE_UNIT_TESTS_RESULT
)
if(NOT OCRE_UNIT_TESTS_RESULT EQUAL 0)
    message(FATAL_ERROR "There is a mistake in the unit tests. The messages above say where.")
endif()
include(${CMAKE_CURRENT_BINARY_DIR}/generated/unit_tests.cmake)

# Build a test of the list as a program, and run it as a part of run-unittests. The functions that it replaces are also
# replaced in the code under test.
function(ocre_add_unit_test name)
    add_executable(test_${name}
        ${OCRE_UNIT_TEST_${name}_SOURCES}
        ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/common/fail_alloc.c
    )

    target_compile_definitions(test_${name} PRIVATE ${OCRE_UNIT_TEST_${name}_OPTIONS})
    target_include_directories(test_${name} PRIVATE
        ${OCRE_UNIT_TEST_INCLUDES}
        ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../src/platform/posix/include
    )

    target_link_libraries(test_${name}
        ${ARGN}
        OcreTestCommon
        Threads::Threads
    )

    foreach(function malloc calloc realloc aligned_alloc strdup ${OCRE_UNIT_TEST_${name}_REPLACES})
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

    set_property(GLOBAL APPEND PROPERTY OCRE_UNIT_TEST_TARGETS run-test_${name})
endfunction()

# Add all the tests of the list whose file is in this directory: ocre_add_unit_tests(DIRECTORY LIBRARY...)
#
# The linker only takes what a test needs from the libraries. So they can be the same for all of them.
function(ocre_add_unit_tests directory)
    foreach(name ${OCRE_UNIT_TESTS})
        if("${OCRE_UNIT_TEST_${name}_DIRECTORY}" STREQUAL directory)
            ocre_add_unit_test(${name} ${ARGN})
        endif()
    endforeach()
endfunction()

# Code under test. None of these needs the WebAssembly runtime.

add_subdirectory(../../src/uthash uthash)
add_subdirectory(../../src/common OcreCommon)
add_subdirectory(../../src/platform/posix OcrePlatform)
add_subdirectory(../../src/runtime OcreRuntime)
add_subdirectory(../../src/shell OcreShell)

ocre_add_unit_tests(common)

add_subdirectory(ocre)
add_subdirectory(shell)
add_subdirectory(platform)
add_subdirectory(posix-ipc)
add_subdirectory(programs)
add_subdirectory(vfs)

foreach(name ${OCRE_UNIT_TESTS})
    if(NOT TARGET test_${name})
        message(FATAL_ERROR "Nobody builds the unit test '${name}'. Use ocre_add_unit_tests(${OCRE_UNIT_TEST_${name}_DIRECTORY}).")
    endif()
endforeach()

get_property(OCRE_UNIT_TEST_TARGETS GLOBAL PROPERTY OCRE_UNIT_TEST_TARGETS)

add_custom_target(run-unittests
    COMMAND python3 ${CMAKE_CURRENT_LIST_DIR}/../Unity/auto/unity_test_summary.py ${CMAKE_CURRENT_BINARY_DIR}/ ""
    DEPENDS ${OCRE_UNIT_TEST_TARGETS}
)

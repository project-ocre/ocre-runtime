# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# The coverage reports need another one
if(NOT CMAKE_C_COMPILER)
    set(CMAKE_C_COMPILER /usr/bin/clang)
endif()

list(APPEND OCRE_SDK_PRELOADED_IMAGES
    "return0"
    "return1"
    "sleep5_return0"
    "print_args"
    "cat"
    "hello-world"
    "filesystem"
)

include(../../sanitizer.cmake)

project(OcreSystemTestPosixIPC LANGUAGES C)

add_subdirectory(../../.. ocre)

ocre_sanitizer_ignore(vmlib)

add_library(Unity STATIC
    ../../Unity/src/unity.c
)

target_include_directories(Unity PUBLIC
    ../../Unity/src
)

# Do not lose the results of the previous tests if one of them crashes or hangs
target_compile_definitions(Unity PUBLIC
    UNITY_USE_FLUSH_STDOUT
)

# These are the same tests used for the Ocre Library, but linked with the client library
list(APPEND OCRE_TESTS
    ../context.c
    ../container.c
    ../input_output.c
    ocred.c
)

foreach(source ${OCRE_TESTS})
    get_filename_component(test ${source} NAME_WE)

    add_executable(test_${test}
        ${source}
        setup.c
    )

    # setup.c needs to start and stop the daemon around each test
    set_source_files_properties(${source} PROPERTIES COMPILE_DEFINITIONS
        "setUp=test_setUp;tearDown=test_tearDown;OCRE_TEST_CLIENT"
    )

    target_link_libraries(test_${test}
        OcreCommon
        OcreClient
        OcreIpc
        OcrePlatform
        # The hash, for the images that the tests make
        OcreOci
        Unity
    )

    add_custom_command(
        OUTPUT test_${test}.testpass
        COMMAND sh ${CMAKE_CURRENT_LIST_DIR}/../../run_test.sh test_${test} ocre ../test_${test}
        DEPENDS
            test_${test}
            ocred
            ocre_cli
            ${CMAKE_CURRENT_LIST_DIR}/../../run_test.sh
        VERBATIM
    )
endforeach()

target_sources(test_ocred PRIVATE
    ../../unit/common/capture.c
    ../../unit/common/http_server.c
)

include(../cli/files.cmake)

# The command line, with the same test as the firmware for Zephyr
add_custom_command(
    OUTPUT test_cli.testpass
    # It has many cases, and most of them have to wait for something. So it needs more time than the other tests.
    COMMAND ${CMAKE_COMMAND} -E env OCRE_TEST_DEFAULT_TIMEOUT=660
        sh ${CMAKE_CURRENT_LIST_DIR}/../../run_test.sh test_cli ocre
        python3 ${CMAKE_CURRENT_LIST_DIR}/../cli/test_cli.py daemon $<TARGET_FILE:ocre_cli> $<TARGET_FILE:ocred>
    DEPENDS
        ocred
        ocre_cli
        ${CMAKE_CURRENT_LIST_DIR}/../../run_test.sh
        ${OCRE_PYTHON_TEST_FILES}
    VERBATIM
)

# The same over the network. It takes as long as everything else together, so it is not a part of run-systests.
foreach(target daemon-tcp daemon-key)
    add_custom_command(
        OUTPUT test_cli_${target}.testpass
        COMMAND ${CMAKE_COMMAND} -E env OCRE_TEST_DEFAULT_TIMEOUT=960
            sh ${CMAKE_CURRENT_LIST_DIR}/../../run_test.sh test_cli_${target} ocre
            python3 ${CMAKE_CURRENT_LIST_DIR}/../cli/test_cli.py ${target} $<TARGET_FILE:ocre_cli> $<TARGET_FILE:ocred>
        DEPENDS
            ocred
            ocre_cli
            ${CMAKE_CURRENT_LIST_DIR}/../../run_test.sh
            ${OCRE_PYTHON_TEST_FILES}
        VERBATIM
    )
endforeach()

# Only the tests that are about the connection. For the coverage, which does not need all the others again.
add_custom_command(
    OUTPUT test_cli_connection.testpass
    COMMAND sh ${CMAKE_CURRENT_LIST_DIR}/../../run_test.sh test_cli_connection ocre
        python3 ${CMAKE_CURRENT_LIST_DIR}/../cli/test_cli.py daemon-key $<TARGET_FILE:ocre_cli> $<TARGET_FILE:ocred> Remote
    DEPENDS
        ocred
        ocre_cli
        ${CMAKE_CURRENT_LIST_DIR}/../../run_test.sh
        ${OCRE_PYTHON_TEST_FILES}
    VERBATIM
)

add_custom_target(run-remote-systests
    COMMAND python3 ${CMAKE_CURRENT_LIST_DIR}/../../Unity/auto/unity_test_summary.py ${CMAKE_CURRENT_BINARY_DIR}/
    DEPENDS
        test_cli_daemon-tcp.testpass
        test_cli_daemon-key.testpass
)

add_custom_target(run-systests
    COMMAND python3 ${CMAKE_CURRENT_LIST_DIR}/../../Unity/auto/unity_test_summary.py ${CMAKE_CURRENT_BINARY_DIR}/
    DEPENDS
        test_context.testpass
        test_container.testpass
        test_input_output.testpass
        test_cli.testpass
        test_ocred.testpass
)

add_custom_target(run-coverage-systests
    DEPENDS test_cli_connection.testpass
)
add_dependencies(run-coverage-systests run-systests)

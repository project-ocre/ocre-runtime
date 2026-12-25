# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(CMAKE_C_COMPILER /usr/bin/clang)

list(APPEND OCRE_SDK_PRELOADED_IMAGES
    "return0.wasm"
    "return1.wasm"
    "sleep5_return0.wasm"
    "print_args.wasm"
    "cat.wasm"
    "hello-world.wasm"
    "blinky.wasm"
    "filesystem.wasm"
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
        "setUp=test_setUp;tearDown=test_tearDown;OCRE_TEST_CONTAINER_HANDLES;OCRE_TEST_NO_OCRE_API"
    )

    target_link_libraries(test_${test}
        OcreCommon
        OcreClient
        OcreIpc
        Unity
    )

    # The helpers of the daemon and the processes of the containers are forks, so the PID (%p) would not make the name of
    # the profile unique. With %m, all the processes of a program merge their profiles into one file.
    add_custom_command(
        OUTPUT test_${test}.testpass
        COMMAND ${CMAKE_COMMAND} -E env LLVM_PROFILE_FILE=${CMAKE_CURRENT_BINARY_DIR}/test_${test}.%m.profraw
            sh ${CMAKE_CURRENT_LIST_DIR}/../../run_test.sh test_${test} ocre ../test_${test}
        DEPENDS
            test_${test}
            ocred
            ocre_cli
        VERBATIM
    )
endforeach()

target_sources(test_ocred PRIVATE
    ../../unit/common/http_server.c
)

# The command line, with the same test as the firmware for Zephyr
add_custom_command(
    OUTPUT test_cli.testpass
    # It has many cases, and most of them have to wait for something. So it needs more time than the other tests.
    COMMAND ${CMAKE_COMMAND} -E env LLVM_PROFILE_FILE=${CMAKE_CURRENT_BINARY_DIR}/test_cli.%m.profraw
        OCRE_TEST_TIMEOUT=600
        sh ${CMAKE_CURRENT_LIST_DIR}/../../run_test.sh test_cli ocre
        python3 ${CMAKE_CURRENT_LIST_DIR}/../cli/test_cli.py daemon $<TARGET_FILE:ocre_cli> $<TARGET_FILE:ocred>
    DEPENDS
        ocred
        ocre_cli
    VERBATIM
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

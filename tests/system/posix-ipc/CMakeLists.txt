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
)

if (SANITIZER)
    string(APPEND CMAKE_C_FLAGS
        " -fsanitize=address"
)
endif()

project(OcreSystemTestPosixIPC LANGUAGES C)

add_subdirectory(../../.. ocre)

add_library(Unity STATIC
    ../../Unity/src/unity.c
)

target_include_directories(Unity PUBLIC
    ../../Unity/src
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
        "setUp=test_setUp;tearDown=test_tearDown"
    )

    target_link_libraries(test_${test}
        OcreCommon
        OcreClient
        OcreIpc
        Unity
    )

    # All of them use the same working directory, so only one can run at a time
    add_custom_command(
        OUTPUT test_${test}.log
        COMMAND cd ocre && LLVM_PROFILE_FILE=../test_${test}.%p.profraw flock -o ../test.lock ../test_${test} > ../test_${test}.log
        COMMAND rm -f test_${test}.testpass test_${test}.testfail
        COMMAND sh -c "[ \"$(tail -1 test_${test}.log)\" = \"OK\" ] && cp test_${test}.log test_${test}.testpass || cp test_${test}.log test_${test}.testfail"
        DEPENDS
            test_${test}
            ocred
            ocre_cli
        VERBATIM
    )
endforeach()

add_custom_target(run-systests
    COMMAND python3 ${CMAKE_CURRENT_LIST_DIR}/../../Unity/auto/unity_test_summary.py ${CMAKE_CURRENT_BINARY_DIR}
    DEPENDS
        test_context.log
        test_container.log
        test_input_output.log
        test_ocred.log
)

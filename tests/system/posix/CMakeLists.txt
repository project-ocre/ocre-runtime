# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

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

if (SANITIZER)
    string(APPEND CMAKE_C_FLAGS
        " -fsanitize=address"
    )
endif()

project(OcreSystemTestPosix LANGUAGES C)

add_subdirectory(../../.. ocre)

include(../apps/apps.cmake)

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

list(APPEND OCRE_TESTS
    lib
    ocre
    context
    container
    input_output
)

file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/src/ocre/var/lib/ocre/images)
file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/src/ocre/var/lib/ocre/containers)

foreach(test ${OCRE_TESTS})
    add_executable(test_${test}
        ../${test}.c
    )

    set_source_files_properties(${CMAKE_CURRENT_LIST_DIR}/../ocre.c PROPERTIES COMPILE_FLAGS
        -DOCRE_TEST_OTHER_CONTEXT_PATH=\\"./othercontext\\"
    )

    target_link_libraries(test_${test}
        OcreCommon
        OcreCore
        Unity
    )

    add_custom_command(
        OUTPUT test_${test}.testpass
        COMMAND ${CMAKE_COMMAND} -E env LLVM_PROFILE_FILE=${CMAKE_CURRENT_BINARY_DIR}/test_${test}.%p.profraw
            sh ${CMAKE_CURRENT_LIST_DIR}/../../run_test.sh test_${test} ocre ../test_${test}
        DEPENDS
            test_${test}
        VERBATIM
    )
endforeach()

add_custom_target(run-systests
    COMMAND python3 ${CMAKE_CURRENT_LIST_DIR}/../../Unity/auto/unity_test_summary.py ${CMAKE_CURRENT_BINARY_DIR}/
    DEPENDS
        test_lib.testpass
        test_ocre.testpass
        test_context.testpass
        test_container.testpass
        test_input_output.testpass
)

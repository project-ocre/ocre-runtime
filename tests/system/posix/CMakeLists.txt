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

include(../../sanitizer.cmake)

project(OcreSystemTestPosix LANGUAGES C)

include(../apps/libc_apps.cmake)

add_subdirectory(../../.. ocre)

ocre_sanitizer_ignore(vmlib)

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
    vfs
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
        OcreVfs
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

# With allocations that fail. All the code of Ocre and the runtime engine is in the program, so this is also for them.
target_sources(test_vfs PRIVATE
    ../../unit/common/fail_alloc.c
)

target_include_directories(test_vfs PRIVATE
    ../../unit/common
)

target_compile_definitions(test_vfs PRIVATE
    OCRE_TEST_FAIL_ALLOC
)

foreach(function malloc calloc realloc strdup eventfd sem_post)
    target_link_options(test_vfs PRIVATE -Wl,--wrap=${function})
endforeach()

if(SANITIZER STREQUAL "thread")
    target_sources(test_context PRIVATE thread_sanitizer_context.c)
    target_sources(test_vfs PRIVATE thread_sanitizer.c)

    target_include_directories(test_vfs PRIVATE
        ../../../wasm-micro-runtime/core/iwasm/include
    )

    target_link_options(test_vfs PRIVATE -Wl,--wrap=wasm_runtime_instantiate)

    # They are much slower with this sanitizer
    target_compile_definitions(test_vfs PRIVATE OCRE_TEST_FEW_RANDOM_RUNS)
endif()

# The driver of docs/vfs/WritingDrivers.md also has its tests in vfs.c
target_sources(test_vfs PRIVATE
    ${OCRE_DOCS_EXAMPLES_DIR}/temperature.c
)

target_include_directories(test_vfs PRIVATE
    ${OCRE_DOCS_EXAMPLES_DIR}
)

# The applications in docs/vfs, with the commands of the page
add_executable(docs_library
    ${OCRE_DOCS_EXAMPLES_DIR}/library.c
)

target_link_libraries(docs_library PRIVATE OcreCore)

add_executable(docs_driver
    ${OCRE_DOCS_EXAMPLES_DIR}/main.c
    ${OCRE_DOCS_EXAMPLES_DIR}/temperature.c
)

target_link_libraries(docs_driver PRIVATE OcreCore OcreVfs)

add_custom_command(
    OUTPUT test_docs.testpass
    COMMAND ${CMAKE_COMMAND} -E env LLVM_PROFILE_FILE=${CMAKE_CURRENT_BINARY_DIR}/test_docs.%p.profraw
        sh ${CMAKE_CURRENT_LIST_DIR}/../../run_test.sh test_docs ocre
        python3 ${CMAKE_CURRENT_LIST_DIR}/../docs/examples.py check library=../docs_library main=../docs_driver
    DEPENDS
        docs_library
        docs_driver
    VERBATIM
)

add_custom_target(run-systests
    COMMAND python3 ${CMAKE_CURRENT_LIST_DIR}/../../Unity/auto/unity_test_summary.py ${CMAKE_CURRENT_BINARY_DIR}/
    DEPENDS
        test_lib.testpass
        test_ocre.testpass
        test_context.testpass
        test_container.testpass
        test_input_output.testpass
        test_vfs.testpass
        test_docs.testpass
)

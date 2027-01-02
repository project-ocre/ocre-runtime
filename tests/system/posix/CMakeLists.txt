# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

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
        # The hash, for the images that the tests make
        OcreOci
        OcreVfs
        Unity
    )

    add_custom_command(
        OUTPUT test_${test}.testpass
        COMMAND sh ${CMAKE_CURRENT_LIST_DIR}/../../run_test.sh test_${test} ocre ../test_${test}
        DEPENDS
            test_${test}
            ${CMAKE_CURRENT_LIST_DIR}/../../run_test.sh
        VERBATIM
    )
endforeach()

# Resolving a name in a container uses a large stack, on every computer. The daemon is another program, and the containers
# of daemonless have the same size.
target_sources(test_container PRIVATE getaddrinfo.c)
target_link_options(test_container PRIVATE -Wl,--wrap=getaddrinfo)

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

foreach(function malloc calloc realloc aligned_alloc strdup eventfd sem_post)
    target_link_options(test_vfs PRIVATE -Wl,--wrap=${function})
endforeach()

if(SANITIZER STREQUAL "thread")
    target_sources(test_context PRIVATE thread_sanitizer_context.c)
    target_sources(test_vfs PRIVATE thread_sanitizer.c)

    target_include_directories(test_vfs PRIVATE
        ../../../wasm-micro-runtime/core/iwasm/include
    )

    target_link_options(test_vfs PRIVATE -Wl,--wrap=wasm_runtime_instantiate_ex2)

    # They are much slower with this sanitizer
    target_compile_definitions(test_vfs PRIVATE OCRE_TEST_FEW_RANDOM_RUNS)
endif()

# The driver of docs/building/application/WritingDrivers.md also has its tests in vfs.c
target_sources(test_vfs PRIVATE
    ${OCRE_DOCS_EXAMPLES_DIR}/temperature.c
)

target_include_directories(test_vfs PRIVATE
    ${OCRE_DOCS_EXAMPLES_DIR}
)

# The applications in the pages about virtual files, with the commands of the page
add_executable(docs_library
    ${OCRE_DOCS_EXAMPLES_DIR}/library.c
)

target_link_libraries(docs_library PRIVATE OcreCore)

add_executable(docs_driver
    ${OCRE_DOCS_EXAMPLES_DIR}/main.c
    ${OCRE_DOCS_EXAMPLES_DIR}/temperature.c
)

target_link_libraries(docs_driver PRIVATE OcreCore OcreVfs)

include(../cli/files.cmake)

add_custom_command(
    OUTPUT test_docs.testpass
    COMMAND sh ${CMAKE_CURRENT_LIST_DIR}/../../run_test.sh test_docs ocre
        python3 ${CMAKE_CURRENT_LIST_DIR}/../docs/examples.py check library=../docs_library main=../docs_driver
    DEPENDS
        docs_library
        docs_driver
        ${CMAKE_CURRENT_LIST_DIR}/../../run_test.sh
        ${OCRE_PYTHON_TEST_FILES}
    VERBATIM
)

# What "make install" gives is enough for an application. The compiler only gets the installed files, with the same
# options as the libraries, which can have a sanitizer or the coverage.
set(OCRE_INSTALLED ${CMAKE_CURRENT_BINARY_DIR}/installed)
separate_arguments(OCRE_INSTALL_C_FLAGS NATIVE_COMMAND "${CMAKE_C_FLAGS}")

add_custom_command(
    OUTPUT test_install.testpass
    COMMAND ${CMAKE_COMMAND} -E rm -rf ${OCRE_INSTALLED}
    COMMAND ${CMAKE_COMMAND} --install ${CMAKE_BINARY_DIR} --prefix ${OCRE_INSTALLED}
    COMMAND ${CMAKE_C_COMPILER} ${OCRE_INSTALL_C_FLAGS} -I${OCRE_INSTALLED}/include
        ${CMAKE_CURRENT_LIST_DIR}/install.c -o test_install -L${OCRE_INSTALLED}/lib
        -lOcreCore -lOcreOci -lOcreRuntimeWamr -lOcreVfs -lOcreUtil -lOcrePlatform -lOcrePlatformEcdsa -lOcreCommon
        -liwasm -lcrypto -lm -ldl -lpthread
    COMMAND sh ${CMAKE_CURRENT_LIST_DIR}/../../run_test.sh test_install ocre ../test_install
    DEPENDS
        install.c
        OcreCore
        OcreRuntimeWamr
        OcreVfs
        OcrePlatform
        OcrePlatformEcdsa
        OcreCommon
        OcrePull
        OcrePlatformDownload
        vmlib
        ${CMAKE_CURRENT_LIST_DIR}/../../run_test.sh
    VERBATIM
)

add_custom_command(
    OUTPUT test_samples.testpass
    COMMAND sh ${CMAKE_CURRENT_LIST_DIR}/../../run_test.sh test_samples ocre
        sh ${CMAKE_CURRENT_LIST_DIR}/samples.sh $<TARGET_FILE:ocre_demo> $<TARGET_FILE:ocre_custom_runtime>
    DEPENDS
        ocre_demo
        ocre_custom_runtime
        samples.sh
        ${CMAKE_CURRENT_LIST_DIR}/../../run_test.sh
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
        test_install.testpass
        test_samples.testpass
)

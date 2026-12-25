# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

project(OcreTestSourceCoverage LANGUAGES NONE)

find_program(LLVM_PROFDATA NAMES llvm-profdata REQUIRED)
find_program(LLVM_COV NAMES llvm-cov REQUIRED)

set(COVERAGE_C_FLAGS "-fprofile-instr-generate -fcoverage-mapping")

# Each group of tests is a separate build, because all of them build Ocre in their own way
#
# add_coverage_tests(NAME DIRECTORY TARGET PROGRAM...)
#
# PROGRAM is a binary that contains the code to be reported, relative to the build directory
function(add_coverage_tests name directory target)
    # Never two at the same time: the runtime engine writes version.h in its source directory, which is the same for all
    get_property(previous GLOBAL PROPERTY OCRE_COVERAGE_TESTS)
    list(TRANSFORM previous APPEND -configure)

    add_custom_target(${name}-configure
        COMMAND ${CMAKE_COMMAND} -S ${CMAKE_CURRENT_LIST_DIR}/../${directory} -B ${name}
            -DCMAKE_C_FLAGS=${COVERAGE_C_FLAGS} -DSANITIZER=OFF
        DEPENDS ${previous}
        VERBATIM
    )

    add_custom_target(${name}
        COMMAND $(MAKE) -C ${name}
        COMMAND $(MAKE) -C ${name} ${target}
        DEPENDS ${name}-configure
        VERBATIM
    )

    foreach(program ${ARGN})
        set_property(GLOBAL APPEND PROPERTY OCRE_COVERAGE_OBJECTS --object=${name}/${program})
    endforeach()

    set_property(GLOBAL APPEND PROPERTY OCRE_COVERAGE_TESTS ${name})
endfunction()

add_coverage_tests(OcreSystemTests system/posix run-systests
    test_lib
    test_ocre
    test_context
    test_container
    test_input_output
    test_vfs
)

add_coverage_tests(OcreSystemTestsIPC system/posix-ipc run-systests
    test_context
    test_container
    test_input_output
    test_ocred
    ocre/src/programs/daemon/ocred/ocred
    ocre/src/programs/daemon/ocre
)

add_coverage_tests(OcreUnitTests unit run-unittests
    ocre/test_library
    ocre/test_context
    ocre/test_container
    ocre/test_container_log
    ocre/test_container_restart
    ocre/test_keep_containers
    ocre/test_restart
    ocre/test_util
    ocre/test_container_config
    ocre/test_container_store
    ocre/test_detach_keys
    ocre/test_line
    ocre/test_log_buffer
    shell/test_shell
    platform/test_download
    platform/test_download_zephyr
    platform/test_file_mmap
    platform/test_file_alloc_read
    platform/test_file_alloc_fread
    posix-ipc/test_protocol
    posix-ipc/test_transport
    posix-ipc/test_pid_file
    vfs/test_vfs
    vfs/test_vfs_watch
    vfs/test_vfs_null
    vfs/test_vfs_timer
    vfs/test_vfs_tcp_client
    vfs/test_vfs_bind
    vfs/test_vfs_gpio
    vfs/test_vfs_mmio
)

get_property(OCRE_COVERAGE_TESTS GLOBAL PROPERTY OCRE_COVERAGE_TESTS)
get_property(OCRE_COVERAGE_OBJECTS GLOBAL PROPERTY OCRE_COVERAGE_OBJECTS)

# Third-party code is not interesting, and the Ocre API has no tests of its own
list(APPEND OCRE_COVERAGE_ARGS
    -instr-profile=default.profdata
    -ignore-filename-regex=/\(zcbor|uthash|ocre_api\)/
    ${OCRE_COVERAGE_OBJECTS}
    --sources ${CMAKE_CURRENT_LIST_DIR}/../../src
)

# Each process creates its own file, including the daemon and the command line
add_custom_target(default.profdata
    COMMAND find ${OCRE_COVERAGE_TESTS} -name "*.profraw" > profraw.txt
    COMMAND ${LLVM_PROFDATA} merge -sparse -f profraw.txt -o default.profdata
    DEPENDS ${OCRE_COVERAGE_TESTS}
    VERBATIM
)

add_custom_target(coverage ALL
    COMMAND ${LLVM_COV} show -format=html -output-dir=coverage -show-branches=count ${OCRE_COVERAGE_ARGS}
    DEPENDS default.profdata
    VERBATIM
)

add_custom_target(report.md
    COMMAND echo "```" > report.md
    COMMAND ${LLVM_COV} report ${OCRE_COVERAGE_ARGS} >> report.md
    COMMAND echo "```" >> report.md
    DEPENDS default.profdata
    VERBATIM
)

# To get both, use this target. With "make coverage report.md", the tests would run twice.
add_custom_target(reports
    DEPENDS coverage report.md
)

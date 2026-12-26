# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

project(OcreTestSourceCoverage LANGUAGES NONE)

find_program(LLVM_PROFDATA NAMES llvm-profdata REQUIRED)
find_program(LLVM_COV NAMES llvm-cov REQUIRED)

set(COVERAGE_C_FLAGS "-fprofile-instr-generate -fcoverage-mapping")

# Each group of tests is a separate build, because all of them build Ocre in their own way. The targets after the first
# one run programs that are not tests, such as the samples.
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

    # One after the other, because they use the same working directory of Ocre. They would all write default.profraw
    # there, so each process gets its own file.
    set(others)
    foreach(other ${ARGN})
        list(APPEND others
            COMMAND ${CMAKE_COMMAND} -E env LLVM_PROFILE_FILE=${CMAKE_CURRENT_BINARY_DIR}/${name}/${other}.%m.profraw
                $(MAKE) -C ${name} ${other}
        )
    endforeach()

    add_custom_target(${name}
        COMMAND $(MAKE) -C ${name}
        COMMAND $(MAKE) -C ${name} ${target}
        ${others}
        DEPENDS ${name}-configure
        VERBATIM
    )

    set_property(GLOBAL APPEND PROPERTY OCRE_COVERAGE_TESTS ${name})
endfunction()

add_coverage_tests(OcreSystemTests system/posix run-systests run-mini run-custom-runtime run-demo)
add_coverage_tests(OcreSystemTestsIPC system/posix-ipc run-systests)
add_coverage_tests(OcreSystemTestsDaemonless system/posix-daemonless run-systests)
add_coverage_tests(OcreUnitTests unit run-unittests)

get_property(OCRE_COVERAGE_TESTS GLOBAL PROPERTY OCRE_COVERAGE_TESTS)

# Third-party code is not interesting
list(APPEND OCRE_COVERAGE_ARGS
    -instr-profile=default.profdata
    -ignore-filename-regex=/\(zcbor|uthash\)/
    @objects.txt
    --sources ${CMAKE_CURRENT_LIST_DIR}/../../src
)

# Each process creates its own file, including the daemon and the command line
add_custom_target(default.profdata
    COMMAND find ${OCRE_COVERAGE_TESTS} -name "*.profraw" > profraw.txt
    COMMAND ${LLVM_PROFDATA} merge -sparse -f profraw.txt -o default.profdata
    DEPENDS ${OCRE_COVERAGE_TESTS}
    VERBATIM
)

# All the programs that contain the code to be reported, so that a new test cannot be forgotten. A program is only in
# the report if it has one of these names: the tests, the programs for the user, and the samples.
add_custom_target(objects.txt
    COMMAND find ${OCRE_COVERAGE_TESTS} -type f -executable
        "(" -name "test_*" -o -name ocre -o -name ocred -o -name "ocre_*" ")"
        -printf "--object=%p\\n" > objects.txt
    DEPENDS ${OCRE_COVERAGE_TESTS}
    VERBATIM
)

add_custom_target(coverage ALL
    COMMAND ${LLVM_COV} show -format=html -output-dir=coverage -show-branches=count ${OCRE_COVERAGE_ARGS}
    DEPENDS default.profdata objects.txt
    VERBATIM
)

add_custom_target(report.md
    COMMAND echo "```" > report.md
    COMMAND ${LLVM_COV} report ${OCRE_COVERAGE_ARGS} >> report.md
    COMMAND echo "```" >> report.md
    DEPENDS default.profdata objects.txt
    VERBATIM
)

# To get both, use this target. With "make coverage report.md", the tests would run twice.
add_custom_target(reports
    DEPENDS coverage report.md
)

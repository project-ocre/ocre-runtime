# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# The tests on Linux. The script report.sh also makes a report together with the ones in the simulators.

cmake_minimum_required(VERSION 3.20.0)

project(OcreTestSourceCoverage LANGUAGES NONE)

# Not clang, as for the other builds of the tests. Its report only has one version of each function, but a function can
# be different on each system. The threads of a process count at the same time.
find_program(COVERAGE_COMPILER NAMES gcc REQUIRED)
set(COVERAGE_C_FLAGS "--coverage -fprofile-update=atomic")

# The programs that do not end with exit() call this function, but only if it is there
set(COVERAGE_LINKER_FLAGS "-Wl,-u,__gcov_dump")

# Each group of tests is a separate build, because all of them build Ocre in their own way. The targets after the first
# one run programs that are not tests, such as the samples.
function(add_coverage_tests name directory target)
    # Never two at the same time: the runtime engine writes version.h in its source directory, which is the same for all
    get_property(previous GLOBAL PROPERTY OCRE_COVERAGE_TESTS)
    list(TRANSFORM previous APPEND -configure)

    # gcc adds to the counts of the last time. So remove them, and run all the tests again. Otherwise, a function would
    # still count as executed after its test is gone.
    add_custom_target(${name}-configure
        COMMAND ${CMAKE_COMMAND} -E make_directory ${name}
        COMMAND find ${name} ( -name *.gcda -o -name *.testpass ) -delete
        COMMAND ${CMAKE_COMMAND} -S ${CMAKE_CURRENT_LIST_DIR}/../${directory} -B ${name}
            -DCMAKE_C_COMPILER=${COVERAGE_COMPILER} -DCMAKE_C_FLAGS=${COVERAGE_C_FLAGS}
            -DCMAKE_EXE_LINKER_FLAGS=${COVERAGE_LINKER_FLAGS} -DSANITIZER=OFF
        DEPENDS ${previous}
        VERBATIM
    )

    # One after the other, because they use the same working directory of Ocre
    set(others)
    foreach(other ${ARGN})
        list(APPEND others COMMAND $(MAKE) -C ${name} ${other})
    endforeach()

    # The threads of a container that computes are very slow here, because they all change the same counters. So only
    # run a part of the random calls. The other jobs run all of them.
    add_custom_target(${name}
        COMMAND $(MAKE) -C ${name}
        COMMAND ${CMAKE_COMMAND} -E env OCRE_TEST_COVERAGE=1 OCRE_TEST_RANDOM_RUNS=2 $(MAKE) -C ${name} ${target}
        ${others}
        DEPENDS ${name}-configure
        VERBATIM
    )

    set_property(GLOBAL APPEND PROPERTY OCRE_COVERAGE_TESTS ${name})
endfunction()

add_coverage_tests(OcreSystemTests system/posix run-systests run-mini run-custom-runtime run-demo)
add_coverage_tests(OcreSystemTestsIPC system/posix-ipc run-coverage-systests)
add_coverage_tests(OcreSystemTestsDaemonless system/posix-daemonless run-systests)
add_coverage_tests(OcreUnitTests unit run-unittests)

get_property(OCRE_COVERAGE_TESTS GLOBAL PROPERTY OCRE_COVERAGE_TESTS)

# What the tests have executed, for a report with the other systems
add_custom_target(coverage.json
    COMMAND ${CMAKE_CURRENT_LIST_DIR}/report.sh collect coverage.json ${OCRE_COVERAGE_TESTS}
    DEPENDS ${OCRE_COVERAGE_TESTS}
    VERBATIM
)

# A report with only these tests
add_custom_target(coverage ALL
    COMMAND ${CMAKE_CURRENT_LIST_DIR}/report.sh report coverage coverage.json
    DEPENDS coverage.json
    VERBATIM
)

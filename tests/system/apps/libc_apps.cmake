# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# The programs of this directory that use the C library. They are too large to have them in the repository, like the ones
# of apps.cmake. So this builds them when CMake is configured, and adds them to the preloaded images. Include it before
# Ocre.

set(OCRE_LIBC_APPS_DIR ${CMAKE_BINARY_DIR}/libc_apps)
file(MAKE_DIRECTORY ${OCRE_LIBC_APPS_DIR})

function(ocre_libc_app name)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/${name}.c)

    execute_process(
        COMMAND /opt/wasi-sdk/bin/clang -Os -s -Wall -Wextra -Werror ${ARGN}
            -o ${OCRE_LIBC_APPS_DIR}/${name}.wasm ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/${name}.c
        COMMAND_ERROR_IS_FATAL ANY
    )
endfunction()


# With the handler for SIGTERM, check docs/containers/WritingContainers.md
ocre_libc_app(vfs --target=wasm32-wasip1 -D_WASI_EMULATED_SIGNAL -lwasi-emulated-signal -Wl,--export=raise)
ocre_libc_app(vfs_random --target=wasm32-wasip1)

set(OCRE_LIBC_THREADS --target=wasm32-wasip1-threads -pthread
    -Wl,--import-memory,--export-memory,--max-memory=1048576 -Wl,-z,stack-size=8192)
ocre_libc_app(vfs_threads ${OCRE_LIBC_THREADS})
ocre_libc_app(vfs_random_threads ${OCRE_LIBC_THREADS})
ocre_libc_app(vfs_race ${OCRE_LIBC_THREADS})

# The test of the POSIX timers of ocre-sdk, which use "timerfd"
set(OCRE_TIMER_DIR ${CMAKE_CURRENT_LIST_DIR}/../../../ocre-sdk)
execute_process(
    COMMAND /opt/wasi-sdk/bin/clang -Os -s ${OCRE_LIBC_THREADS} -D_WASI_EMULATED_SIGNAL
        -I${OCRE_TIMER_DIR}/ocre-sdk/include-timer -I${OCRE_TIMER_DIR}/ocre-sdk/include
        -o ${OCRE_LIBC_APPS_DIR}/posix_timers.wasm ${OCRE_TIMER_DIR}/testing/timer/main.c
        ${OCRE_TIMER_DIR}/ocre-sdk/timer.c ${OCRE_TIMER_DIR}/ocre-sdk/timerfd.c -lwasi-emulated-signal
    COMMAND_ERROR_IS_FATAL ANY
)

# The programs in the pages about virtual files, also the ones for the host. They are tested as they are there.
set(OCRE_DOCS_EXAMPLES_DIR ${CMAKE_BINARY_DIR}/docs_examples)
find_program(OCRE_DOCS_PYTHON NAMES python3 REQUIRED)

execute_process(
    COMMAND ${OCRE_DOCS_PYTHON} ${CMAKE_CURRENT_LIST_DIR}/../docs/examples.py build ${OCRE_DOCS_EXAMPLES_DIR}
    COMMAND_ERROR_IS_FATAL ANY
)

file(GLOB_RECURSE OCRE_DOCS_PAGES ${CMAKE_CURRENT_LIST_DIR}/../../../docs/*.md)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${OCRE_DOCS_PAGES})

# An image of each one, with the same name

foreach(program
    ${OCRE_LIBC_APPS_DIR}/posix_timers
    ${OCRE_LIBC_APPS_DIR}/vfs
    ${OCRE_LIBC_APPS_DIR}/vfs_race
    ${OCRE_LIBC_APPS_DIR}/vfs_random
    ${OCRE_LIBC_APPS_DIR}/vfs_random_threads
    ${OCRE_LIBC_APPS_DIR}/vfs_threads
)
    get_filename_component(name ${program} NAME)
    execute_process(
        COMMAND ${OCRE_DOCS_PYTHON} ${CMAKE_CURRENT_LIST_DIR}/../../../ocre-sdk/tools/ocre-image build
            -t ${name} -o ${program}.tar ${program}.wasm
        COMMAND_ERROR_IS_FATAL ANY
    )
    list(APPEND OCRE_PRELOADED_IMAGES ${program}.tar)
endforeach()

# The pages have already made these ones

foreach(name button room verbose)
    list(APPEND OCRE_PRELOADED_IMAGES ${OCRE_DOCS_EXAMPLES_DIR}/${name}.tar)
endforeach()

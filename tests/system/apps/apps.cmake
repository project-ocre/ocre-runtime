# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# The programs of this directory are in the repository as C headers, so only who changes them has to build them, with
# "make test-apps". This always builds all of them, and updates the headers in the source directory.

set(OCRE_TEST_APPS
    cli
    environ
    files
    hostile
    network
    server
    shared_heap
    sleep
    sockets
)

foreach(name ${OCRE_TEST_APPS})
    # Without the C library, they are small, and each call reaches the runtime as it is in the source
    list(APPEND commands
        COMMAND /opt/wasi-sdk/bin/clang --target=wasm32-wasip1 -Os -Wall -Werror -fno-builtin -nostdlib
            -matomics -mbulk-memory -Wl,--no-entry -Wl,--export=_start -Wl,--strip-all
            -o ${name}.wasm ${CMAKE_CURRENT_LIST_DIR}/${name}.c
        COMMAND od -v -An -tx1 ${name}.wasm > ${name}.hex
        COMMAND awk -v name=${name} -f ${CMAKE_CURRENT_LIST_DIR}/header.awk ${name}.hex
            > ${CMAKE_CURRENT_LIST_DIR}/${name}_wasm.h
    )
endforeach()

file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/test_apps)

add_custom_target(test-apps ${commands}
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/test_apps
    VERBATIM
)

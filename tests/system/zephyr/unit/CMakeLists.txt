# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

set(OCRE_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../../..)

list(APPEND ZEPHYR_EXTRA_MODULES ${OCRE_ROOT})

list(APPEND EXTRA_DTC_OVERLAY_FILE fstab.overlay)

include(../qemu.cmake)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})

project (ocre_system_test_unit)

include(../unity.cmake)

set(UNIT ${OCRE_ROOT}/tests/unit)

target_sources(app
    PRIVATE
    ../../unit.c
    ${UNIT}/common/fail_alloc.c
    ${UNIT}/common/files.c
    ${UNIT}/ocre/oci/oci_fixture.c
    ${UNIT}/vfs/mounted.c
    # The firmware has no remote control, so it also does not have these
    ${OCRE_ROOT}/src/ipc/address.c
    ${OCRE_ROOT}/src/ipc/key.c
    ${OCRE_ROOT}/src/ipc/protocol.c
    ${OCRE_ROOT}/src/ipc/remote_none.c
    ${OCRE_ROOT}/src/platform/common/tls_none.c
)

# The tests of the list, each one with its own names for main(), setUp() and tearDown(). The lines are such as:
# UNIT_TEST(restart, "ocre/restart.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${UNIT}/boards.inc)
file(STRINGS ${UNIT}/boards.inc lines REGEX "^UNIT_TEST")

foreach(line ${lines})
    if(line MATCHES "^UNIT_TEST(_ZEPHYR)?\\((.+), \"(.+)\"\\)$")
        target_sources(app PRIVATE ${UNIT}/${CMAKE_MATCH_3})
        set_source_files_properties(${UNIT}/${CMAKE_MATCH_3} PROPERTIES
            # As on Linux, the tests can use all the functions of the C library. A name that is not there is an error, and
            # not an int.
            COMPILE_OPTIONS "-include;${UNIT}/common/board_test.h;-Werror=implicit-function-declaration"
            COMPILE_DEFINITIONS "BOARD_TEST=${CMAKE_MATCH_2};_GNU_SOURCE="
        )
    elseif(line MATCHES "^UNIT_TEST_WRAP\\((.+)\\)$")
        zephyr_ld_options(-Wl,--wrap=${CMAKE_MATCH_1})
    elseif(line MATCHES "^UNIT_TEST_DATA\\(\"(.+)\"\\)$")
        set_property(SOURCE ../../unit.c APPEND PROPERTY OBJECT_DEPENDS ${OCRE_ROOT}/${CMAKE_MATCH_1})
    endif()
endforeach()

target_compile_definitions(app
    PRIVATE
    OCRE_IPC_REQUEST_MAX=4096
    OCRE_TEST_BOARD_DIRECTORY="/lfs/unit"
    OCRE_TEST_ROOT="${OCRE_ROOT}"
)

target_include_directories(app
    PRIVATE
    ${UNIT}/common
    ${UNIT}/ocre/oci
    ${UNIT}/vfs
    ${OCRE_ROOT}/src/ipc/include
    ${OCRE_ROOT}/src/ocre
)

target_link_libraries(app
    PUBLIC
    OcreCore
    OcreOci
    OcrePlatform
    OcreVfs
    Unity
)

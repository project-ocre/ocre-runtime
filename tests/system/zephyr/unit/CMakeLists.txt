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
set(GENERATED ${CMAKE_CURRENT_BINARY_DIR}/generated)

# The list of the tests, and what each of them needs. Without an exception there, a test runs here too.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${UNIT}/unit_tests.py ${UNIT}/boards.py)
execute_process(
    COMMAND ${PYTHON_EXECUTABLE} ${UNIT}/boards.py generate zephyr ${GENERATED}
    RESULT_VARIABLE result
)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "There is a mistake in the unit tests. The messages above say where.")
endif()
include(${GENERATED}/unit_tests.cmake)

target_sources(app PRIVATE ../../unit.c ${OCRE_UNIT_TEST_HELPERS})
set_property(SOURCE ../../unit.c APPEND PROPERTY OBJECT_DEPENDS "${OCRE_UNIT_TEST_DATA}")
zephyr_ld_options(${OCRE_UNIT_TEST_LINKER_OPTIONS})

# What the tests and the files for all of them need
add_library(unit_test_options INTERFACE)

target_compile_definitions(unit_test_options
    INTERFACE
    # The same sizes as in the firmware: check src/programs/zephyr/CMakeLists.txt
    OCRE_IPC_REQUEST_MAX=4096
    OCRE_IPC_STREAM_WINDOW=2048
    OCRE_IPC_STREAM_CHUNK=1024
    OCRE_TEST_BOARD_DIRECTORY="/lfs/unit"
    OCRE_TEST_ROOT="${OCRE_ROOT}"
)

target_include_directories(unit_test_options INTERFACE ${GENERATED} ${OCRE_UNIT_TEST_INCLUDES})

target_link_libraries(unit_test_options
    INTERFACE
    OcreCore
    OcreOci
    OcrePlatform
    OcreVfs
    Unity
)

# The tests call the code of the shell, the server and the remote control, but are not built with its options

target_link_libraries(app
    PUBLIC
    unit_test_options
    $<LINK_ONLY:OcreShell>
    $<LINK_ONLY:OcreServer>
    $<LINK_ONLY:OcreIpc>
)

# Each test is one object, where only its main(), setUp(), tearDown() and the functions that it replaces are visible, with
# the name of the test. So it can have files of the library again, with other options, and the other tests and the library
# do not see them.
foreach(name ${OCRE_UNIT_TESTS})
    add_library(unit_test_${name} OBJECT ${OCRE_UNIT_TEST_${name}_SOURCES})
    target_link_libraries(unit_test_${name} PRIVATE unit_test_options zephyr_interface)
    add_dependencies(unit_test_${name} zephyr_generated_headers)

    target_compile_definitions(unit_test_${name} PRIVATE _GNU_SOURCE= ${OCRE_UNIT_TEST_${name}_OPTIONS})

    # As on Linux, the tests can use all the functions of the C library. A name that is not there is an error, and not an
    # int. These are options of the files, and not of the target, because Zephyr includes a file with options too, and it
    # has to be the first one. Otherwise, struct stat is another one than in Zephyr on native_sim.
    set_property(SOURCE ${OCRE_UNIT_TEST_${name}_SOURCES} PROPERTY COMPILE_OPTIONS
        "-include;${UNIT}/common/board_test.h;-Werror=implicit-function-declaration"
    )

    set(object ${CMAKE_CURRENT_BINARY_DIR}/unit_tests/${name}.o)
    add_custom_command(OUTPUT ${object}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/unit_tests
        COMMAND ${CMAKE_LINKER} -r -o ${object}.all $<TARGET_OBJECTS:unit_test_${name}>
        COMMAND ${CMAKE_OBJCOPY} ${OCRE_UNIT_TEST_${name}_SYMBOLS} ${object}.all ${object}
        DEPENDS unit_test_${name} $<TARGET_OBJECTS:unit_test_${name}> ${GENERATED}/unit_tests.cmake
        COMMAND_EXPAND_LISTS
        VERBATIM
    )
    set_source_files_properties(${object} PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
    target_sources(app PRIVATE ${object})
endforeach()

# The keys that the test oci_firmware_keys has, as with OCRE_TRUST_FILES. The ones of the firmware have the same name.
if(TARGET unit_test_oci_firmware_keys)
    set(KEY_FILES ${UNIT}/ocre/oci/data/trusted.pem ${UNIT}/ocre/oci/data/other.pem)
    file(MAKE_DIRECTORY ${GENERATED}/keys)
    add_custom_command(OUTPUT ${GENERATED}/keys/trusted_keys.inc
        COMMAND ${PYTHON_EXECUTABLE} ${OCRE_ROOT}/src/ocre/oci/trusted_keys.py ${GENERATED}/keys/trusted_keys.inc
            "P-384 P-521" ${KEY_FILES}
        DEPENDS ${OCRE_ROOT}/src/ocre/oci/trusted_keys.py ${KEY_FILES}
        VERBATIM
    )
    target_sources(unit_test_oci_firmware_keys PRIVATE ${GENERATED}/keys/trusted_keys.inc)
    target_include_directories(unit_test_oci_firmware_keys PRIVATE ${GENERATED}/keys)
endif()

# A thread that waits looks again by itself after this time. With one hour, the test does not end if nothing wakes it up.
target_compile_definitions(OcreVfs PRIVATE OCRE_VFS_MAX_WAIT=3600000000000)

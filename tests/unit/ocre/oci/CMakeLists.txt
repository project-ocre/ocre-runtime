# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# The reader of OCI images

add_library(OcreTestOci STATIC
    oci_fixture.c
)

target_include_directories(OcreTestOci PUBLIC
    .
    ../../../../src/ocre
)

target_link_libraries(OcreTestOci PUBLIC
    OcreOci
    OcreTestLibrary
)

ocre_add_unit_tests(ocre/oci OcreTestOci)

find_package(OpenSSL REQUIRED)
target_link_libraries(test_oci_ecdsa_errors OpenSSL::Crypto)

# The keys that the test oci_firmware_keys has, as with OCRE_TRUST_FILES
add_custom_command(OUTPUT trusted_keys.inc
    COMMAND python3 ${CMAKE_CURRENT_LIST_DIR}/../../../../src/ocre/oci/trusted_keys.py
        ${CMAKE_CURRENT_BINARY_DIR}/trusted_keys.inc "P-384 P-521" ${CMAKE_CURRENT_LIST_DIR}/data/trusted.pem
        ${CMAKE_CURRENT_LIST_DIR}/data/other.pem
    DEPENDS ../../../../src/ocre/oci/trusted_keys.py data/trusted.pem data/other.pem
    VERBATIM
)

target_sources(test_oci_firmware_keys PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/trusted_keys.inc)
target_include_directories(test_oci_firmware_keys PRIVATE ${CMAKE_CURRENT_BINARY_DIR})

get_filename_component(OCRE_TEST_SOURCES ../../../../src ABSOLUTE)

# Such a firmware would accept everything, so its build has to fail if only signed images are wanted
foreach(option "" -DCONFIG_OCRE_ONLY_SIGNED_IMAGES)
    try_compile(IS_COMPILED ${CMAKE_CURRENT_BINARY_DIR}/no_signatures ${CMAKE_CURRENT_LIST_DIR}/no_signatures.c
        CMAKE_FLAGS "-DINCLUDE_DIRECTORIES=${OCRE_TEST_SOURCES}/platform/include;${OCRE_TEST_SOURCES}/platform/posix/include;${OCRE_TEST_SOURCES}/ocre;${OCRE_TEST_SOURCES}/common/include"
        COMPILE_DEFINITIONS ${option}
    )

    if((option AND IS_COMPILED) OR NOT (option OR IS_COMPILED))
        message(FATAL_ERROR "A firmware without signatures, with '${option}': built is '${IS_COMPILED}'")
    endif()

    unset(IS_COMPILED CACHE)
endforeach()

# Random data for the reader. It is not a part of run-unittests, because it runs until somebody stops it. It needs clang.
if(CMAKE_C_COMPILER_ID MATCHES Clang)
    # The reader itself has to tell libFuzzer which code was reached, so it is compiled again
    get_target_property(OCI_SOURCES OcreOci SOURCES)
    get_target_property(OCI_DIR OcreOci SOURCE_DIR)
    list(TRANSFORM OCI_SOURCES PREPEND ${OCI_DIR}/)

    # It includes these two
    list(FILTER OCI_SOURCES EXCLUDE REGEX "/(keys|signature)\\.c$")

    add_executable(fuzz_oci EXCLUDE_FROM_ALL
        fuzz.c
        ${OCI_SOURCES}
    )

    target_include_directories(fuzz_oci PRIVATE
        ../../../../src/ocre
        ../../../../src/core_json/include
        ../../../../src/miniz/include
        ../../../../src/ocre/oci/miniz
    )

    target_link_libraries(fuzz_oci
        OcreCore
        OcrePlatform
        OcrePlatformEcdsa
        OcreVfs
    )

    target_compile_options(fuzz_oci PRIVATE -fsanitize=fuzzer)
    target_link_options(fuzz_oci PRIVATE -fsanitize=fuzzer)
endif()

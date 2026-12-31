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

ocre_add_unit_test(oci_names
    SOURCES names.c
    LIBRARIES OcreTestOci
)

ocre_add_unit_test(oci_image_names
    SOURCES image_names.c
    LIBRARIES OcreTestOci
    WRAP write
)

ocre_add_unit_test(oci_info
    SOURCES info.c
    LIBRARIES OcreTestOci
)

ocre_add_unit_test(oci_signatures
    SOURCES signatures.c
    LIBRARIES OcreTestOci
    WRAP ocre_platform_ecdsa_check_key ocre_platform_ecdsa_hash ocre_platform_ecdsa_verify
)

find_package(OpenSSL REQUIRED)

ocre_add_unit_test(oci_ecdsa
    SOURCES ecdsa.c
    LIBRARIES OcreTestOci OpenSSL::Crypto
)

# A firmware can have only one type of keys
foreach(type 384 521)
    ocre_add_unit_test(oci_only_p${type}
        SOURCES one_type_of_keys.c
        LIBRARIES OcreTestOci
    )

    target_compile_definitions(test_oci_only_p${type} PRIVATE ONLY_P${type})
endforeach()

ocre_add_unit_test(oci_without_signatures
    SOURCES without_signatures.c
    LIBRARIES OcreTestOci
)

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

add_custom_command(OUTPUT trusted_keys.inc
    COMMAND python3 ${CMAKE_CURRENT_LIST_DIR}/../../../../src/ocre/oci/trusted_keys.py
        ${CMAKE_CURRENT_BINARY_DIR}/trusted_keys.inc "P-384 P-521" ${CMAKE_CURRENT_LIST_DIR}/data/trusted.pem
        ${CMAKE_CURRENT_LIST_DIR}/data/other.pem
    DEPENDS ../../../../src/ocre/oci/trusted_keys.py data/trusted.pem data/other.pem
    VERBATIM
)

ocre_add_unit_test(oci_firmware_keys
    SOURCES firmware_keys.c ${CMAKE_CURRENT_BINARY_DIR}/trusted_keys.inc
    LIBRARIES OcreTestOci
)

target_include_directories(test_oci_firmware_keys PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_compile_definitions(test_oci_firmware_keys PRIVATE OCRE_HAS_FIRMWARE_KEYS)

ocre_add_unit_test(oci_only_signed_images
    SOURCES only_signed_images.c
    LIBRARIES OcreTestOci
)

target_compile_definitions(test_oci_only_signed_images PRIVATE
    OCRE_ROOT="${CMAKE_CURRENT_LIST_DIR}/../../../.."
)

ocre_add_unit_test(oci_settings
    SOURCES settings.c
    LIBRARIES OcreTestOci
)

ocre_add_unit_test(oci_requirements
    SOURCES requirements.c
    LIBRARIES OcreTestOci
)

ocre_add_unit_test(oci_json
    SOURCES json.c
    LIBRARIES OcreTestOci
)

ocre_add_unit_test(oci_documents
    SOURCES documents.c
    LIBRARIES OcreTestOci
)

ocre_add_unit_test(oci_files
    SOURCES files.c
    LIBRARIES OcreTestOci
)

ocre_add_unit_test(oci_tar
    SOURCES tar.c
    LIBRARIES OcreTestOci
)

ocre_add_unit_test(oci_layers
    SOURCES layers.c
    LIBRARIES OcreTestOci
    WRAP ocre_platform_sha256_create ocre_platform_sha256_update ocre_platform_sha256_finish
)

ocre_add_unit_test(oci_without_gzip
    SOURCES without_gzip.c
    LIBRARIES OcreTestOci
)

ocre_add_unit_test(oci_load
    SOURCES load.c
    LIBRARIES OcreTestOci
    WRAP write fsync rename ocre_platform_get_free_space ocre_platform_malloc ocre_platform_reserve_space
        ocre_platform_ecdsa_verify
)

ocre_add_unit_test(oci_save
    SOURCES save.c
    LIBRARIES OcreTestOci
    WRAP write
)

ocre_add_unit_test(oci_store
    SOURCES store.c
    LIBRARIES OcreTestOci
    WRAP readdir
)

ocre_add_unit_test(oci_images
    SOURCES images.c
    LIBRARIES OcreTestOci
)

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

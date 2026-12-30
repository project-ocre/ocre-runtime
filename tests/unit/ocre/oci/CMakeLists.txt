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

target_compile_definitions(OcreTestOci PUBLIC
    OCRE_TEST_OCI_DATA="${CMAKE_CURRENT_LIST_DIR}/data"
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
    WRAP write fsync rename ocre_platform_get_free_space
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
        OcreVfs
    )

    target_compile_options(fuzz_oci PRIVATE -fsanitize=fuzzer)
    target_link_options(fuzz_oci PRIVATE -fsanitize=fuzzer)
endif()

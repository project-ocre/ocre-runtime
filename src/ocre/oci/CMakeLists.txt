# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# The reader of OCI images, and their storage

add_library(OcreOci)

target_sources(OcreOci
    PRIVATE
    digest.c
    document.c
    files.c
    info.c
    json.c
    layer.c
    load.c
    names.c
    needs.c
    program.c
    read_files.c
    reference.c
    requirements.c
    save.c
    settings.c
    store.c
    tar.c
    text.c
    wanted.c
    ../../platform/common/sha256.c
)

# On Zephyr, this is an option
if(NOT CONFIG_OCRE OR CONFIG_OCRE_IMAGE_GZIP)
    target_sources(OcreOci PRIVATE ../../miniz/miniz_tinfl.c)
endif()

# The types of keys that can sign the images, also options
if(NOT CONFIG_OCRE OR CONFIG_OCRE_SIGNATURE_P384)
    list(APPEND SIGNATURE_TYPES P-384)
endif()

if(NOT CONFIG_OCRE OR CONFIG_OCRE_SIGNATURE_P521)
    list(APPEND SIGNATURE_TYPES P-521)
endif()

list(JOIN SIGNATURE_TYPES " " SIGNATURE_TYPES)

if(SIGNATURE_TYPES)
    target_sources(OcreOci PRIVATE keys.c signature.c)
endif()

target_link_libraries(OcreOci
    PUBLIC
    # Its options, and the interface for the hash
    OcrePlatform
    # Paths, files and lists, and the errors
    OcreUtil
    # Which driver serves a protocol. A firmware can be without virtual files.
    $<TARGET_NAME_IF_EXISTS:OcreVfs>
    PRIVATE
    # On Zephyr, this is a part of OcrePlatform
    $<TARGET_NAME_IF_EXISTS:OcrePlatformEcdsa>
)

target_include_directories(OcreOci
    PRIVATE
    ../../core_json/include
    ../../miniz/include
    # The settings of miniz
    miniz
)

# The public keys that sign the images, in a firmware
if(OCRE_TRUST_FILES)
    foreach(file ${OCRE_TRUST_FILES})
        if(NOT IS_ABSOLUTE "${file}" OR NOT EXISTS "${file}")
            message(FATAL_ERROR "OCRE_TRUST_FILES: there is no file with the absolute path '${file}'")
        endif()
    endforeach()

    # With make, a file that is not in the list anymore changes nothing else
    file(CONFIGURE OUTPUT trusted_keys.list CONTENT "${SIGNATURE_TYPES}\n${OCRE_TRUST_FILES}\n" @ONLY)

    add_custom_command(OUTPUT trusted_keys.inc
        COMMAND python3 ${CMAKE_CURRENT_LIST_DIR}/trusted_keys.py ${CMAKE_CURRENT_BINARY_DIR}/trusted_keys.inc
            "${SIGNATURE_TYPES}" ${OCRE_TRUST_FILES}
        DEPENDS ${CMAKE_CURRENT_LIST_DIR}/trusted_keys.py ${OCRE_TRUST_FILES}
            ${CMAKE_CURRENT_BINARY_DIR}/trusted_keys.list
        COMMENT "Generating the trusted keys"
        VERBATIM
    )

    target_sources(OcreOci PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/trusted_keys.inc)
    target_include_directories(OcreOci PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
    target_compile_definitions(OcreOci PRIVATE OCRE_HAS_FIRMWARE_KEYS)
endif()

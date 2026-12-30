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
    ecdsa.c
    files.c
    info.c
    json.c
    keys.c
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
    signature.c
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

target_link_libraries(OcreOci
    PUBLIC
    # Its options, and the interface for the hash
    OcrePlatform
    # Paths, files and lists, and the errors
    OcreUtil
    # Which driver serves a protocol. A firmware can be without virtual files.
    $<TARGET_NAME_IF_EXISTS:OcreVfs>
)

target_include_directories(OcreOci
    PRIVATE
    ../../core_json/include
    ../../miniz/include
    # The settings of miniz
    miniz
)

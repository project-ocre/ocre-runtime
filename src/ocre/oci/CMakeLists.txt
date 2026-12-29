# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# The reader of OCI images. Nothing uses it yet, so it is a library of its own.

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
    reference.c
    requirements.c
    save.c
    settings.c
    store.c
    tar.c
    text.c
    ../../miniz/miniz_tinfl.c
    ../../platform/common/sha256.c
)

target_link_libraries(OcreOci
    PUBLIC
    # Its options, and the interface for the hash
    OcrePlatform
    # The hash itself, and the errors
    OcreCore
    # Which driver serves a protocol
    OcreVfs
)

target_include_directories(OcreOci
    PRIVATE
    ../../core_json/include
    ../../miniz/include
    # The settings of miniz
    miniz
)

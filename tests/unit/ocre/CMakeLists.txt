# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# The Ocre Library always registers the WAMR runtime. Replace it by a fake, so the tests control what the containers do.
add_library(OcreRuntimeWamr STATIC
    fake_runtime.c
)

target_include_directories(OcreRuntimeWamr PUBLIC
    .
    ../../../src/runtime/wamr-wasip1/include
)

target_link_libraries(OcreRuntimeWamr PUBLIC
    OcreRuntime
    OcreVfs
    Threads::Threads
)

add_subdirectory(../../../src/ocre OcreCore)

add_library(OcreTestLibrary STATIC
    ocre_fixture.c
)

target_link_libraries(OcreTestLibrary PUBLIC
    OcreCore
    OcreRuntimeWamr
    OcreTestCommon
    PRIVATE
    OcrePlatform
)

ocre_add_unit_tests(ocre OcreTestOci OcreTestLibrary OcrePlatform OcreVfs uthash)

# Only these need libcurl
foreach(name pull registry)
    target_link_libraries(test_${name} OcrePull)
endforeach()

add_subdirectory(oci)

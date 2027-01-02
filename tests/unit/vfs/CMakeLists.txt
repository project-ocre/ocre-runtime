# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

add_subdirectory(../../../src/vfs OcreVfs)

# A thread that waits looks again by itself after this time. With one second, a test would not see that nothing woke
# it up: it would only be slower. With one hour, the test does not end, and its time limit says it.
target_compile_definitions(OcreVfs PRIVATE
    OCRE_VFS_MAX_WAIT=3600000000000
)

add_library(OcreTestVfs STATIC
    mounted.c
)

target_include_directories(OcreTestVfs PUBLIC
    .
)

target_link_libraries(OcreTestVfs PUBLIC
    OcreVfs
    OcreTestCommon
)

ocre_add_unit_tests(vfs OcreTestVfs OcrePlatform)

# On Linux, the functions of Zephyr are fakes
target_include_directories(test_vfs_gpio PRIVATE zephyr)

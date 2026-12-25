# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

ocre_add_unit_test(restart
    SOURCES
        restart.c
        ../../../src/programs/common/restart.c
)

target_include_directories(test_restart PRIVATE
    ../../../src/programs/common
)

ocre_add_unit_test(user_directory
    SOURCES
        user_directory.c
        ../../../src/programs/daemonless/user_directory.c
    WRAP getpwuid
)

target_include_directories(test_user_directory PRIVATE
    ../../../src/programs/daemonless
)

ocre_add_unit_test(store
    SOURCES
        store.c
        ../../../src/programs/common/store.c
    LIBRARIES OcreTestLibrary OcrePlatform
    WRAP fsync
)

target_include_directories(test_store PRIVATE
    ../../../src/programs/common
)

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

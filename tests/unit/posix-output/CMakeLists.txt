# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

add_subdirectory(../../../src/output OcreOutput)

ocre_add_unit_test(output
    SOURCES output.c
    LIBRARIES OcreOutput
)

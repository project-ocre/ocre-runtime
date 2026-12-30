# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

ocre_add_unit_test(shell
    SOURCES
        shell.c
        fake_ocre.c
    LIBRARIES
        OcreShell
        OcrePlatform
        OcreRuntime
        OcreCommon
    WRAP
        poll
)

# Only the headers of the Ocre Library. The functions are in fake_ocre.c.
target_include_directories(test_shell PRIVATE
    ../../../src/ocre/include
)

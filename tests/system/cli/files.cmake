# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# What the tests in Python read, so that they run again if it has changed: test_cli.py and examples.py. Both of them also
# take commands and examples from the documentation.

file(GLOB_RECURSE OCRE_PYTHON_TEST_FILES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_LIST_DIR}/*.py
    ${CMAKE_CURRENT_LIST_DIR}/../docs/*.py
    ${CMAKE_CURRENT_LIST_DIR}/../apps/*_wasm.h
    ${CMAKE_CURRENT_LIST_DIR}/../../../docs/*.md
)

list(APPEND OCRE_PYTHON_TEST_FILES
    ${CMAKE_CURRENT_LIST_DIR}/../../../docs/guards.py
    ${CMAKE_CURRENT_LIST_DIR}/../../../ocre-sdk/tools/ocre-image
)

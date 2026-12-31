# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# The list of everything that is in the programs for Linux, with the licenses. Check docs/contributing/Sbom.md.

option(OCRE_SBOM "Add what is needed to create the SBOM of the programs, with the target sbom" OFF)

if(NOT OCRE_SBOM)
    return()
endif()

# The debug information has the names of the source files, and the map has what the compiler adds. The code is the same.
string(APPEND CMAKE_C_FLAGS " -g")
string(APPEND CMAKE_ASM_FLAGS " -g")
string(APPEND CMAKE_EXE_LINKER_FLAGS " -Wl,-Map=%.map")

find_package(Python3 3.12 REQUIRED COMPONENTS Interpreter)

set(OCRE_SBOM_COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_LIST_DIR}/../scripts/sbom/linux.py
    --build ${CMAKE_BINARY_DIR}
)

add_custom_target(sbom
    COMMAND ${OCRE_SBOM_COMMAND} --name ocre-client --output sbom/ocre-client.spdx.json
        $<TARGET_FILE:ocre_cli>
    COMMAND ${OCRE_SBOM_COMMAND} --name ocre-server --output sbom/ocre-server.spdx.json
        $<TARGET_FILE:ocred>
    COMMAND ${OCRE_SBOM_COMMAND} --name ocre-daemonless --output sbom/ocre-daemonless.spdx.json
        $<TARGET_FILE:ocre>
    COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_LIST_DIR}/../scripts/sbom/check.py
        sbom/ocre-client.spdx.json sbom/ocre-server.spdx.json sbom/ocre-daemonless.spdx.json
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    DEPENDS ocred ocre_cli ocre
    VERBATIM
)

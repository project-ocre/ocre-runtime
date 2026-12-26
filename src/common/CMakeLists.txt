# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Check if we are in a git repository
execute_process(
    COMMAND git rev-parse --git-dir
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    OUTPUT_VARIABLE GIT_DIR
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)

if(GIT_DIR)
    message(STATUS "Detected git repository. Automatic commit ID tracking is enabled.")
    if(OCRE_COMMIT_ID_IN_SRC_DIR)
        add_custom_command(
            OUTPUT commit_id.h
            COMMAND sh -c "echo '/* Auto-generated file. DO NOT EDIT */' > commit_id.h"
            COMMAND sh -c "echo \"#define GIT_COMMIT_ID \\\"$(git describe --always --abbrev=0 --exclude='*' --dirty)\\\"\" >> commit_id.h"
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            VERBATIM
            DEPENDS always_rebuild
        )
          add_custom_target(ocre_commit_id DEPENDS commit_id.h)
    else()
        add_custom_command(
            OUTPUT commit_id.h
            COMMAND sh -c "echo '/* Auto-generated file. DO NOT EDIT */' > ${CMAKE_CURRENT_BINARY_DIR}/include/commit_id.h"
            COMMAND sh -c "echo \"#define GIT_COMMIT_ID \\\"$(git describe --always --abbrev=0 --exclude='*' --dirty)\\\"\" >> ${CMAKE_CURRENT_BINARY_DIR}/include/commit_id.h"
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            VERBATIM
            DEPENDS always_rebuild
        )
    endif()
endif()

file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/include/ocre)

# Generate build info header file in binary dir for every build
add_custom_command(
    OUTPUT include/build_info.h
    COMMAND sh -c "echo \"#define OCRE_BUILD_HOST_INFO \\\"$ENV{USER} @ $(uname -a)\\\"\" > include/build_info.h"
    COMMAND sh -c "echo \"#define OCRE_BUILD_DATE \\\"$(date +'%Y-%m-%d %H:%M:%S %Z')\\\"\" >> include/build_info.h"
    VERBATIM
    DEPENDS always_rebuild
)

# dummy command used to make the custom commands be re-run on every build (not just configure)
add_custom_command(
    OUTPUT always_rebuild
    COMMAND cmake -E echo
)

add_library(OcreCommon)

# if we are not in a git repository, just fail automatically if we are missing commit_id.h
target_sources(OcreCommon
    PRIVATE
    common.c
    include/build_info.h
    commit_id.h
)

target_include_directories(OcreCommon
    PRIVATE
    ${CMAKE_CURRENT_BINARY_DIR}/include
    PUBLIC
    include
)

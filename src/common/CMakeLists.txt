# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# The archive with the source code of a release has the commit in this file. It is not a git repository, but it can be
# inside the repository of somebody else. So the file comes first, as it does for the compiler.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/commit_id.h)
    message(STATUS "Using the commit ID of ${CMAKE_CURRENT_SOURCE_DIR}/commit_id.h")
    set(OCRE_COMMIT_ID_FILE commit_id.h)
else()
    execute_process(
        COMMAND git rev-parse --git-dir
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE GIT_DIR
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
    )

    if(NOT GIT_DIR)
        message(FATAL_ERROR "This is not a git repository, and there is no ${CMAKE_CURRENT_SOURCE_DIR}/commit_id.h")
    endif()

    message(STATUS "Detected git repository. Automatic commit ID tracking is enabled.")
    add_custom_command(
        OUTPUT include/commit_id.h
        COMMAND sh -c "echo '/* Auto-generated file. DO NOT EDIT */' > ${CMAKE_CURRENT_BINARY_DIR}/include/commit_id.h"
        COMMAND sh -c "echo \"#define GIT_COMMIT_ID \\\"$(git describe --always --abbrev=0 --exclude='*' --dirty)\\\"\" >> ${CMAKE_CURRENT_BINARY_DIR}/include/commit_id.h"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        VERBATIM
        DEPENDS always_rebuild
    )
    set(OCRE_COMMIT_ID_FILE include/commit_id.h)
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

target_sources(OcreCommon
    PRIVATE
    common.c
    error.c
    include/build_info.h
    ${OCRE_COMMIT_ID_FILE}
)

target_include_directories(OcreCommon
    PRIVATE
    ${CMAKE_CURRENT_BINARY_DIR}/include
    PUBLIC
    include
)

# Only for the log
target_link_libraries(OcreCommon
    PRIVATE
    OcrePlatform
)

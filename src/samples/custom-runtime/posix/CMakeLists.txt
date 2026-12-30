# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

project (ocre_sample_custom_runtime LANGUAGES C)

add_executable(ocre_custom_runtime
    ../main.c
    ../script_runtime.c
)

target_compile_definitions(ocre_custom_runtime
    PRIVATE
    IMAGES_DIRECTORY="${CMAKE_CURRENT_LIST_DIR}/../images"
)

target_link_libraries(ocre_custom_runtime
    PUBLIC
    OcreCore
)

set(THREADS_PREFER_PTHREAD_FLAG TRUE)
find_package(Threads)
target_link_libraries(ocre_custom_runtime PRIVATE Threads::Threads)

add_custom_target(run-custom-runtime
    COMMAND ${CMAKE_CURRENT_BINARY_DIR}/ocre_custom_runtime
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/../../../..
    DEPENDS ocre_custom_runtime
)

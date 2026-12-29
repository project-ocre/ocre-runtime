# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

project (ocre_sample_demo LANGUAGES C)

# It needs the WASI SDK to build its images, so build it only on request
add_executable(ocre_demo EXCLUDE_FROM_ALL
    ../main.c
)

target_link_libraries(ocre_demo
    PUBLIC
    OcreCore
)

set(THREADS_PREFER_PTHREAD_FLAG TRUE)
find_package(Threads)
target_link_libraries(ocre_demo PRIVATE Threads::Threads)

foreach(image IN ITEMS ${OCRE_DEMO_IMAGES})
    add_dependencies(ocre_demo ocre_image_${image})
endforeach()

add_custom_target(run-demo
    COMMAND pwd
    COMMAND ${CMAKE_CURRENT_BINARY_DIR}/ocre_demo
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/../../../..
    DEPENDS ocre_demo
)

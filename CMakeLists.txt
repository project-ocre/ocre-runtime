# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

project(ocre LANGUAGES C)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(CMAKE_C_STANDARD 99)

set(WAMR_BUILD_PLATFORM linux)

option(OCRE_BUILD_DEMO_CONTAINERS "Build demo containers from ocre-sdk (requires WASI SDK)" ON)

if(OCRE_BUILD_DEMO_CONTAINERS)
    include (src/samples/demo/demo_containers.cmake)
endif()

# uthash
add_subdirectory(src/uthash)

# core
add_subdirectory(src/common)
add_subdirectory(src/ocre)
add_subdirectory(src/runtime)

# runtime
include (cmake/wamr.cmake)
add_subdirectory(src/runtime/wamr-wasip1)

# platform
add_subdirectory(src/platform/posix)

# platform
add_subdirectory(src/shell)

# communication between Ocre processes
add_subdirectory(src/ipc)

# output and logs of the containers
add_subdirectory(src/output)

# samples
add_subdirectory(src/samples/mini/posix)
add_subdirectory(src/samples/demo/posix)

# programs

# the containers run in the ocred daemon, controlled by the ocre command line
add_subdirectory(src/programs/daemon)

# the containers run in the ocre command itself
add_subdirectory(src/programs/daemonless)

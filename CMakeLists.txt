# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

project(ocre LANGUAGES C)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(CMAKE_C_STANDARD 99)

set(WAMR_BUILD_PLATFORM linux)

# By default, the programs use the build directory
option(OCRE_SYSTEM_PATHS "Use /var/lib/ocre and /run/ocre by default, to install the programs in the system" OFF)

# This adds options for the compiler, so it is before the libraries
include (cmake/sbom.cmake)

# The images of the demo are only built together with it
include (src/samples/demo/demo_containers.cmake)

# uthash
add_subdirectory(src/uthash)

# core
add_subdirectory(src/common)
add_subdirectory(src/ocre)
add_subdirectory(src/runtime)
add_subdirectory(src/vfs)

# runtime
include (cmake/wamr.cmake)
add_subdirectory(src/runtime/wamr-wasip1)

# platform
add_subdirectory(src/platform/posix)

# platform
add_subdirectory(src/shell)

# communication between Ocre processes
add_subdirectory(src/ipc)

# samples
add_subdirectory(src/samples/mini/posix)
add_subdirectory(src/samples/custom-runtime/posix)
add_subdirectory(src/samples/demo/posix)

# programs

add_subdirectory(src/programs/common)

# the containers are managed by the ocred daemon, controlled by the ocre command line
add_subdirectory(src/programs/daemon)

# the containers are managed by the ocre command line itself
add_subdirectory(src/programs/daemonless)

# how to install the programs
include (cmake/install.cmake)

# the packages of the distributions. "cpack -G DEB" or "cpack -G RPM" creates them.
if (OCRE_SYSTEM_PATHS)
    include (cmake/packages.cmake)
endif()

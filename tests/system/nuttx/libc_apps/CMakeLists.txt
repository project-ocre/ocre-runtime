# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

# The programs of the suite "vfs", which use the C library, and the examples of the pages about virtual files. NuttX is
# not built with CMake here: build.sh only configures this to build them, and reads the list of the images.

project(OcreTestLibcApps LANGUAGES NONE)

include(../../apps/libc_apps.cmake)

list(JOIN OCRE_PRELOADED_IMAGES "\n" images)
file(WRITE ${CMAKE_BINARY_DIR}/images.txt "${images}\n")

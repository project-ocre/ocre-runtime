# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

add_executable(ocred
    ocred.c
    helper.c
    log_file.c
    pid_file.c
)

target_link_libraries(ocred
    PRIVATE
    OcreContainerProcess
)

# For the packages of the distributions
if (OCRE_SYSTEM_PATHS)
    target_compile_definitions(ocred PRIVATE DEFAULT_PID_FILE="/run/ocre/ocred.pid")
endif()

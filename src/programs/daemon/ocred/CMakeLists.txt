# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

add_executable(ocred
    ocred.c
    helper.c
    ../../common/bridge.c
    log_file.c
    pid_file.c
)

target_link_libraries(ocred
    PRIVATE
    OcreContainerProcess
    OcreOutput
    OcreRemote
)

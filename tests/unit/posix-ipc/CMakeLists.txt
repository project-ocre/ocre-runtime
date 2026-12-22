# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

add_subdirectory(../../../src/ipc OcreIpc)

ocre_add_unit_test(protocol
    SOURCES protocol.c
    LIBRARIES OcreIpc
)

ocre_add_unit_test(transport
    SOURCES transport.c
    LIBRARIES OcreIpc
    WRAP sendmsg recvmsg
)

ocre_add_unit_test(pid_file
    SOURCES
        pid_file.c
        ../../../src/samples/daemon/posix/server/pid_file.c
)

target_include_directories(test_pid_file PRIVATE
    ../../../src/samples/daemon/posix/server
)

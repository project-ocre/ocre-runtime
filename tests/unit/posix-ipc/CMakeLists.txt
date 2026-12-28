# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

add_subdirectory(../../../src/ipc OcreIpc)

ocre_add_unit_test(protocol
    SOURCES protocol.c
    LIBRARIES OcreIpc
)

# A test compares the requests with the page that describes them
target_compile_definitions(test_protocol PRIVATE
    OCRE_PROTOCOL_PAGE="${CMAKE_CURRENT_LIST_DIR}/../../../docs/how-it-works/ControlProtocol.md"
)

ocre_add_unit_test(address
    SOURCES address.c
    LIBRARIES OcreRemote
)

ocre_add_unit_test(channel
    SOURCES channel.c
    LIBRARIES OcreRemote
)

ocre_add_unit_test(key
    SOURCES key.c
    LIBRARIES OcreRemote
)

# Also for a client with other settings than ours
find_package(OpenSSL REQUIRED)

ocre_add_unit_test(tls
    SOURCES tls.c
    LIBRARIES OcreRemote OcrePlatformTls OcrePlatform OpenSSL::SSL
)

ocre_add_unit_test(remote
    SOURCES remote.c
    LIBRARIES OcreRemote
)

# For NuttX, which is only a server in the network
ocre_add_unit_test(remote_none
    SOURCES
        remote_none.c
        ../../../src/ipc/remote_none.c
    LIBRARIES OcreIpc
)

ocre_add_unit_test(transport
    SOURCES transport.c
    LIBRARIES OcreIpc OcrePlatform
    WRAP sendmsg recvmsg
)

# With a default path that the test can use, as if this was the one of the packages
ocre_add_unit_test(system_socket
    SOURCES
        system_socket.c
        ../../../src/ipc/transport.c
    LIBRARIES OcreIpc OcrePlatform
)

target_compile_definitions(test_system_socket PRIVATE
    OCRE_IPC_DEFAULT_SOCKET_PATH="/tmp/ocre-test-system/ocre.sock"
)

ocre_add_unit_test(pid_file
    SOURCES
        pid_file.c
        ../../../src/programs/daemon/ocred/pid_file.c
)

target_include_directories(test_pid_file PRIVATE
    ../../../src/programs/daemon/ocred
)

ocre_add_unit_test(server
    SOURCES
        server.c
        ../../../src/programs/daemon/ocred/server.c
    LIBRARIES OcreIpc OcrePlatform uthash
)

target_include_directories(test_server PRIVATE
    ../../../src/programs/daemon/ocred
)

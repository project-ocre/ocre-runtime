# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

add_subdirectory(../../../src/ipc OcreIpc)

ocre_add_unit_tests(posix-ipc OcreRemote OcreIpc OcrePlatform uthash)

# Also for a client with other settings than ours
find_package(OpenSSL REQUIRED)
target_link_libraries(test_tls OcrePlatformTls OpenSSL::SSL)

# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# A module of Zephyr with the commands that only the firmware for test_cli.py has. build.sh adds it.

zephyr_library()
zephyr_library_sources(memory.c only_signed.c)
zephyr_library_sources_ifdef(CONFIG_DNS_RESOLVER name_server.c)
zephyr_library_sources_ifdef(CONFIG_NET_NATIVE connections.c)
zephyr_library_include_directories(
    ../../../../src/ocre
    ../../../../src/platform/include
    ../../../../src/platform/zephyr/include
)

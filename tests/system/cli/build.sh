#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Build the firmware sample for test_cli.py, in the directory "build". Run it from the workspace of west.
#
# Usage: build.sh BOARD [ARG...]
#
# The other arguments are for CMake, such as -DCONFIG_... With OCRE_TEST_COVERAGE=1, which is only for native_sim, the
# test also writes which lines it executes. Check tests/coverage/report.sh.

set -e

if [ $# -lt 1 ]; then
    echo "Usage: $0 BOARD [ARG...]"
    exit 2
fi

CLI=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$CLI/../../.." && pwd)
BOARD="$1"
shift

# test_cli.py creates the certificates of its servers with these
python3 "$CLI/test_cli.py" certificates build.certificates
CERTIFICATES="$PWD/build.certificates/ec/ca.pem;$PWD/build.certificates/rsa/ca.der"

# Each download reads all the certificates, so this also tests that Mbed TLS accepts the ones of a release
FIRMWARE_CERTIFICATES=$(grep '^/' "$ROOT/src/samples/firmware/certificates.conf")
CERTIFICATES="$CERTIFICATES;$(echo "$FIRMWARE_CERTIFICATES" | paste -s -d ';' -)"
set -- "-DOCRE_HTTPS_CA_FILES=$CERTIFICATES" "$@"

case "$BOARD" in
    native_sim*)
        set -- "-DEXTRA_CONF_FILE=boards/overlay-nsos.conf;$CLI/firmware.conf;$CLI/remote.conf" "$@"
        ;;
    mps2/an521/*)
        # QEMU
        set -- "-DEXTRA_CONF_FILE=$CLI/firmware.conf;$CLI/qemu.conf" "$@"
        ;;
    *)
        # The image is in the firmware, because a board can have no network
        mkdir -p build.images
        python3 "$CLI/test_cli.py" image build.images/cli.tar

        # The firmware does not have the files for UDP yet. B-U585I-IOT02A has no network.
        case "$BOARD" in
            b_u585i_iot02a*) ;;
            *) set -- -DCONFIG_OCRE_VFS_NET_UDP=y "$@" ;;
        esac

        set -- "-DEXTRA_CONF_FILE=$CLI/board.conf" "-DOCRE_PRELOADED_IMAGES=$PWD/build.images/cli.tar" "$@"
        ;;
esac

# The commands that are only for the test
set -- "-DEXTRA_ZEPHYR_MODULES=$CLI/zephyr" "$@"

[ -z "$OCRE_TEST_COVERAGE" ] || set -- "$@" -DCONFIG_COVERAGE=y

west build -p always -d build -b "$BOARD" "$ROOT/src/samples/firmware/zephyr" -- "$@"

# If this firmware has code that only the unit tests for Linux know, they have to run here too
exec "$ROOT/tests/unit/boards.py" check-build zephyr build

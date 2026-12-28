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
CERTIFICATES="$CERTIFICATES;$(grep '^/' "$ROOT/src/samples/firmware/certificates.conf" | paste -s -d ';' -)"
set -- "-DOCRE_HTTPS_CA_FILES=$CERTIFICATES" "$@"

case "$BOARD" in
    native_sim*)
        set -- "-DEXTRA_CONF_FILE=boards/overlay-nsos.conf;$CLI/firmware.conf" "$@"
        ;;
    mps2/an521/*)
        # QEMU
        FILES="$ROOT/tests/system/zephyr/shell/boards/mps2_an521_cpu0"
        set -- "-DEXTRA_CONF_FILE=$FILES.conf;$CLI/firmware.conf;$CLI/qemu.conf" \
            "-DEXTRA_DTC_OVERLAY_FILE=$FILES.overlay" \
            "-DQEMU_KERNEL_OPTION=-device;loader,file=$PWD/build/zephyr/merged.hex" "$@"
        ;;
    *)
        # The image is in the firmware, because a board can have no network
        mkdir -p build.images
        python3 "$CLI/test_cli.py" image build.images/cli.wasm
        set -- "-DEXTRA_CONF_FILE=$CLI/board.conf" "-DOCRE_PRELOADED_IMAGES=$PWD/build.images/cli.wasm" "$@"
        ;;
esac

[ -z "$OCRE_TEST_COVERAGE" ] || set -- "$@" -DCONFIG_COVERAGE=y

exec west build -p always -d build -b "$BOARD" "$ROOT/src/samples/firmware/zephyr" -- "$@"

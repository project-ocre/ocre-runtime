#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Build one of the system tests for NuttX.
#
# Usage: build.sh BOARD SUITE [BUILD_DIR]
#
# BOARD is one of the firmware sample, or the name of a file in the configs directory. SUITE is the name of a test
# program in tests/system or in this directory, or "cli" for the end-to-end tests, tests/system/cli/test_cli.py.
#
# This uses the script of the firmware sample, and adds the tests and their options.

set -e

if [ $# -lt 2 ]; then
    echo "Usage: $0 BOARD SUITE [BUILD_DIR]"
    exit 2
fi

BOARD="$1"
SUITE="$2"
BUILD_DIR="${3:-build}"

HERE="$(cd "$(dirname "$0")" && pwd)"

mkdir -p "$BUILD_DIR"

if [ "$SUITE" = cli ]; then
    CONFIG=cli
    IMAGES=

    # The others download it. A real board could have no network.
    case "$BOARD" in
        sim | qemu-*) ;;
        *)
            IMAGES="$BUILD_DIR/cli.wasm"
            "$HERE/../cli/test_cli.py" image "$IMAGES"
            ;;
    esac
else
    CONFIG=suite
    IMAGES="blinky return0 return1 sleep5_return0 print_args cat hello-world filesystem"

    OCRE_TEST_SOURCE="$SUITE.c"
    [ ! -f "$HERE/$SUITE.c" ] || OCRE_TEST_SOURCE="nuttx/$SUITE.c"
    if [ ! -f "$HERE/../$OCRE_TEST_SOURCE" ]; then
        echo "Unknown suite: $SUITE"
        exit 2
    fi

    # The makefile of the test uses it. The object of the previous suite has the same name.
    export OCRE_TEST_SOURCE
    rm -f "$BUILD_DIR/apps/testing/ocre/.built" "$BUILD_DIR"/apps/testing/ocre/suite.c*.o
fi

set --
[ ! -f "$HERE/configs/$BOARD.conf" ] || set -- "$@" -c "$HERE/configs/$BOARD.conf"
# These names have no spaces
for IMAGE in $IMAGES; do
    set -- "$@" -i "$IMAGE"
done

exec "$HERE/../../../src/samples/firmware/nuttx/build.sh" "$@" -c "$HERE/configs/$CONFIG.conf" -a "$HERE/apps" \
    "$BOARD" "$BUILD_DIR"

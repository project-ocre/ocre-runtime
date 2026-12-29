#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Run a system test that was already built with build.sh.
#
# Usage: run.sh BOARD [BUILD_DIR] [TIMEOUT] [SUITE]
#
# NuttX does not exit when the tests finish, so stop it when they print the result. The exit status is zero only if all
# the tests passed. TIMEOUT is in seconds. With SUITE, it also fails if the tests are the ones of another suite: all the
# suites are built in the same directory.

BOARD="$1"
BUILD_DIR="${2:-build}"
TIMEOUT="${3:-300}"
SUITE="${4:-}"

case "$BOARD" in
    sim) COMMAND="$BUILD_DIR/nuttx/nuttx" ;;
    mps2-an521) COMMAND="qemu-system-arm -M mps2-an521 -nographic -kernel $BUILD_DIR/nuttx/nuttx" ;;
    *)
        echo "Usage: $0 BOARD [BUILD_DIR] [TIMEOUT] [SUITE]"
        exit 2
        ;;
esac

# To write the data of the coverage, it has to end. Check main.c of the test.
ENDS=
! grep -q "^CONFIG_COVERAGE_ALL=y" "$BUILD_DIR/nuttx/.config" || ENDS="-e"

exec "$(dirname "$0")/../zephyr/run.py" $ENDS -t "$TIMEOUT" -c "$COMMAND" ${SUITE:+-s "${SUITE#client_}.c"}

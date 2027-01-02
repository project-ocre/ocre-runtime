#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Build and run some of the system tests for NuttX.
#
# Usage: run_suites.sh BOARD [SUITE...]
#
# "cli-remote" is the same as "cli", with the ocre command of this computer, over the network.
#
# Without suites, it runs all the ones for this board. If one fails, the others still run. After each suite, it shows the
# results so far, so the last lines have all of them, and they are there too if somebody stops it.

if [ $# -lt 1 ]; then
    echo "Usage: $0 BOARD [SUITE...]"
    exit 2
fi

DIRECTORY=$(cd "$(dirname "$0")" && pwd)
BOARD="$1"
shift

# In QEMU, the board for the command line is another one, because it needs a network
if [ $# -eq 0 ]; then
    case "$BOARD" in
        mps2-an521) set -- lib ocre context container client_context client_container client_input_output input_output vfs programs download unit ;;
        qemu-armv7a) set -- cli cli-remote ;;
        *) set -- lib ocre context container client_context client_container client_input_output input_output vfs programs download unit cli cli-remote ;;
    esac
fi

# The ocre command of this computer
build_client() {
    cmake -S "$DIRECTORY/../../.." -B build/client && cmake --build build/client --target ocre_cli
}

# Usage: suite_directory SUITE
suite_directory() {
    # The command line has another configuration. In the same directory, NuttX would build everything again.
    case "$1" in
        cli | cli-remote) echo "build/$BOARD-cli" ;;
        *) echo "build/$BOARD" ;;
    esac
}

# The programs add what they execute to the data of the last time, which can be from another version of the source code
if [ -n "$OCRE_TEST_COVERAGE" ]; then
    for suite in "$@"; do
        build=$(suite_directory "$suite")
        [ ! -d "$build" ] || find "$build" -name '*.gcda' -exec rm -f {} +
    done
fi

RESULTS=""
STATUS=0

for suite in "$@"; do
    build=$(suite_directory "$suite")

    printf '\n===== %s: build =====\n' "$suite"
    if ! "$DIRECTORY/build.sh" "$BOARD" "${suite%-remote}" "$build" || { [ "$suite" = cli-remote ] && ! build_client; }; then
        result="FAILED to build"
    elif ! "$DIRECTORY/../../unit/boards.py" check-build nuttx "$build"; then
        result="FAILED: a unit test is missing"
    else
        printf '\n===== %s: run =====\n' "$suite"
        if [ "$suite" = cli ]; then
            "$DIRECTORY/../cli/test_cli.py" nuttx "$BOARD" "$build"
        elif [ "$suite" = cli-remote ]; then
            "$DIRECTORY/../cli/test_cli.py" nuttx "$BOARD" "$build" --remote build/client/src/programs/daemon/ocre
        else
            "$DIRECTORY/run.sh" "$BOARD" "$build" 600 "$suite"
        fi

        if [ $? -eq 0 ]; then
            result="passed"
        else
            result="FAILED"
        fi
    fi

    [ "$result" = "passed" ] || STATUS=1
    RESULTS="$RESULTS$suite: $result
"
    printf '\n===== Results on %s =====\n%s' "$BOARD" "$RESULTS"
done

exit $STATUS

#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Build and run some of the system tests, on native_sim or QEMU. Run it from the workspace of west.
#
# Usage: run_suites.sh BOARD [SUITE...]
#
# A suite is the name of a directory next to this script. Without suites, it runs all of them. If one fails, the others
# still run. After each suite, it shows the results so far, so the last lines have all of them, and they are there too if
# somebody stops it. With OCRE_TEST_COVERAGE=1, which is only for native_sim, the tests also write which lines they
# execute. Check tests/coverage/report.sh.

if [ $# -lt 1 ]; then
    echo "Usage: $0 BOARD [SUITE...]"
    exit 2
fi

DIRECTORY=$(cd "$(dirname "$0")" && pwd)
BOARD="$1"
shift

if [ $# -eq 0 ]; then
    SUITES=$("$DIRECTORY/../suites.py" list zephyr) || exit 1
    # shellcheck disable=SC2086 # these are several arguments
    set -- $SUITES
fi

RESULTS=""
STATUS=0

for suite in "$@"; do
    printf '\n===== %s: build =====\n' "$suite"
    if ! west build -p always -d "build/$suite" -b "$BOARD" "$DIRECTORY/$suite" \
        ${OCRE_TEST_COVERAGE:+-- -DCONFIG_COVERAGE=y}; then
        result="FAILED to build"
    elif ! "$DIRECTORY/../../unit/boards.py" check-build zephyr "build/$suite"; then
        result="FAILED: a unit test is missing"
    else
        # The file with the tests of the suite, to be sure that this is the program that ran
        source="$suite.c"
        [ ! -f "$DIRECTORY/$suite/main.c" ] || source="$suite/main.c"

        printf '\n===== %s: run =====\n' "$suite"
        if "$DIRECTORY/run.py" -s "$source" "build/$suite"; then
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

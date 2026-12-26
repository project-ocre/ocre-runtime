#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Run a Unity test program and keep its output, also when it fails.
#
# Usage: run_test.sh NAME DIRECTORY COMMAND [ARG...]
#
# Runs COMMAND in DIRECTORY, and creates these files in the current directory:
#
#   NAME.log       standard output
#   NAME.err       standard error: messages from Ocre, and reports from the sanitizers
#   NAME.testpass  copy of the log, only if it passed
#   NAME.testfail  copy of the log, only if it failed
#
# It prints the names of the tests, or the complete output if something failed.
#
# Fails if the command fails, does not finish in time, does not report success in the last line, or has run no test.

if [ $# -lt 3 ]; then
    echo "Usage: $0 NAME DIRECTORY COMMAND [ARG...]"
    exit 2
fi

NAME="$1"
DIRECTORY="$2"
shift 2

# In seconds. A test that hangs should fail instead of blocking the CI.
TIMEOUT="${OCRE_TEST_TIMEOUT:-300}"

# Also the coverage of the previous run, because each process creates its own file
rm -f "$NAME.testpass" "$NAME.testfail" "$NAME".*.profraw

# The tests in the same directory also share the working directory of Ocre, and only one context can use it at a time.
# So never run two of them at the same time, even with "make -j".
exec 9> "$DIRECTORY/run_test.lock"
if ! flock 9; then
    echo "===== $NAME: failed to lock $DIRECTORY/run_test.lock ====="
    exit 1
fi

(cd "$DIRECTORY" && exec timeout -k 10 "$TIMEOUT" "$@") < /dev/null > "$NAME.log" 2> "$NAME.err" 9>&-
STATUS=$?

# A program of Unity without tests also ends with OK
if [ $STATUS -eq 0 ] && [ "$(tail -n 1 "$NAME.log")" = "OK" ] && ! grep -q '^0 Tests ' "$NAME.log"; then
    cp "$NAME.log" "$NAME.testpass"

    # The names of the tests, so that it is possible to see in the log of CI what has run. The ones of Unity are in the
    # output, and the ones of Python in the error.
    echo "===== $NAME: passed ====="
    grep -hE ':(PASS|IGNORE)|\.\.\. (ok|skipped)' "$NAME.log" "$NAME.err" | sed 's#^.*/tests/##' || true
    grep -hE '^[0-9]+ Tests ' "$NAME.log" || true
    exit 0
fi

cp "$NAME.log" "$NAME.testfail"

echo "===== $NAME: standard error ====="
cat "$NAME.err"
echo "===== $NAME: standard output ====="
cat "$NAME.log"

if [ $STATUS -eq 124 ] || [ $STATUS -eq 137 ]; then
    echo "===== $NAME did not finish in $TIMEOUT seconds ====="
elif grep -q '^0 Tests ' "$NAME.log"; then
    echo "===== $NAME has run no test ====="
fi

echo "===== $NAME FAILED with status $STATUS. The output is in $(pwd)/$NAME.log and $NAME.err ====="

exit 1

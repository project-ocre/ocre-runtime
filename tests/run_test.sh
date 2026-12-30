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
#   NAME.err       standard error: messages from Ocre
#   NAME.sanitizer reports from the sanitizers, only if there are any
#   NAME.testpass  copy of the log, only if it passed
#   NAME.testfail  copy of the log, only if it failed
#
# It prints the names of the tests, or the complete output if something failed.
#
# Fails if the command fails, does not finish in time, does not report success in the last line, or has run no test. It
# also fails if a sanitizer has found an error in any process that the command has started, or if one of these processes
# does not end.
#
# The limits are in seconds: OCRE_TEST_TIMEOUT is for the user, and OCRE_TEST_DEFAULT_TIMEOUT for who calls this script.

if [ $# -lt 3 ]; then
    echo "Usage: $0 NAME DIRECTORY COMMAND [ARG...]"
    exit 2
fi

NAME="$1"
DIRECTORY="$2"
shift 2

# A test that hangs should fail instead of blocking the CI
TIMEOUT="${OCRE_TEST_TIMEOUT:-${OCRE_TEST_DEFAULT_TIMEOUT:-300}}"

case "$TIMEOUT" in
    '' | *[!0-9]*) echo "The limit of a test is a number of seconds, and not '$TIMEOUT'"; exit 2 ;;
esac

# The end-to-end tests have their own limit, and then tell where they are and clean up. So it has to be before this one.
# With 0, there is no limit, for example for a debugger.
if [ "$TIMEOUT" -eq 0 ]; then
    export OCRE_CLI_TIMEOUT="${OCRE_CLI_TIMEOUT:-0}"
elif [ "$TIMEOUT" -gt 120 ]; then
    export OCRE_CLI_TIMEOUT="${OCRE_CLI_TIMEOUT:-$((TIMEOUT - 60))}"
else
    export OCRE_CLI_TIMEOUT="${OCRE_CLI_TIMEOUT:-$((TIMEOUT / 2 + 1))}"
fi

rm -f "$NAME.testpass" "$NAME.testfail" "$NAME.sanitizer"

# The tests in the same directory also share the working directory of Ocre, and only one context can use it at a time.
# So never run two of them at the same time, even with "make -j".
exec 9> "$DIRECTORY/run_test.lock"
if ! flock 9; then
    echo "===== $NAME: failed to lock $DIRECTORY/run_test.lock ====="
    exit 1
fi

# Many processes are not children of the test: the ones of the containers, their supervisors, and the ones of the daemon.
# Nobody looks at their exit status, and what they write can be in the log of a container, which is then removed. So each
# process writes the reports of its sanitizer to a file here. Another user can also be one of them.
REPORTS="$(mktemp -d /tmp/ocre-reports.XXXXXX)" || exit 1
trap 'rm -rf "$REPORTS"' EXIT
chmod 1777 "$REPORTS"

START=$(date +%s)
(
    cd "$DIRECTORY" || exit 1
    export ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}log_path=$REPORTS/report"
    export TSAN_OPTIONS="${TSAN_OPTIONS:+$TSAN_OPTIONS:}log_path=$REPORTS/report"
    exec timeout -k 10 "$TIMEOUT" "$@"
) < /dev/null > "$NAME.log" 2> "$NAME.err" 9>&-
STATUS=$?
SECONDS_USED=$(($(date +%s) - START))

# A sanitizer looks for leaks when its process ends, which can be after the end of the test. All of these processes have
# inherited the variables above. On a slow computer, this can take some time.
running() {
    grep -lsF "$REPORTS" /proc/[0-9]*/environ
}

DEADLINE=$(($(date +%s) + 30))
while [ -n "$(running)" ] && [ "$(date +%s)" -lt "$DEADLINE" ]; do
    sleep 0.2
done

# If the test has crashed, its daemon can still be there. The next test could not start its own one.
LEFT="$(running | while IFS=/ read -r _ _ PID _; do
    echo "$PID: $(tr '\0' ' ' 2> /dev/null < "/proc/$PID/cmdline")"
    kill -KILL "$PID"
done 2> /dev/null)"

# These two warnings are not errors. The first one is there after each fork() of a program with several threads, and the
# second one if a thread ends while the sanitizer looks for leaks.
if grep -qsvE "Running thread .* was not suspended\. False leaks are possible\.$|Unable to get registers from thread" \
    "$REPORTS"/*; then
    cat "$REPORTS"/* > "$NAME.sanitizer"
fi

# A program of Unity without tests also ends with OK
if [ $STATUS -eq 0 ] && [ ! -f "$NAME.sanitizer" ] && [ -z "$LEFT" ] && [ "$(tail -n 1 "$NAME.log")" = "OK" ] &&
    ! grep -q '^0 Tests ' "$NAME.log"; then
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

if [ -f "$NAME.sanitizer" ]; then
    echo "===== $NAME: reports from the sanitizers ====="
    cat "$NAME.sanitizer"
fi

if [ -n "$LEFT" ]; then
    echo "===== $NAME: these processes did not end ====="
    echo "$LEFT"
fi

if [ "$TIMEOUT" -gt 0 ] && { [ $STATUS -eq 124 ] || { [ $STATUS -eq 137 ] && [ "$SECONDS_USED" -ge "$TIMEOUT" ]; }; }; then
    echo "===== $NAME did not finish in $TIMEOUT seconds ====="
elif [ $STATUS -eq 137 ]; then
    echo "===== $NAME was killed after $SECONDS_USED seconds, for example because there was not enough memory ====="
elif grep -q '^0 Tests ' "$NAME.log"; then
    echo "===== $NAME has run no test ====="
fi

echo "===== $NAME FAILED with status $STATUS. The output is in $(pwd)/$NAME.log and $NAME.err ====="

exit 1

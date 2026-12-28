#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Check what the samples do if something is missing. Who copies their code also copies how it handles an error.
#
# Usage: samples.sh DEMO CUSTOM_RUNTIME

DEMO=$(realpath "$1")
CUSTOM_RUNTIME=$(realpath "$2")
FAILURES=0

# Usage: check NAME PROGRAM TEXT. The program has to fail, and to tell the reason.
check() {
    "$2" > output.txt 2>&1
    STATUS=$?

    if [ $STATUS -eq 1 ] && grep -qF "$3" output.txt; then
        echo "samples.sh:$1:PASS"
    else
        echo "samples.sh:$1:FAIL: status $STATUS, and this output:"
        cat output.txt
        FAILURES=$((FAILURES + 1))
    fi
}

DIRECTORY=$(mktemp -d)
trap 'rm -rf "$DIRECTORY"' EXIT
cd "$DIRECTORY" || exit 1

# The working directory is relative to the current one. Check config.h of the platform. Here, it has no images.
mkdir -p src/ocre/var/lib
check demo_without_images "$DEMO" "Failed to create container: "

# Here, it cannot be created
rm -rf src
echo "This is not a directory" > src
check custom_runtime_without_directory "$CUSTOM_RUNTIME" "Failed to run the containers"

echo
echo "-----------------------"
echo "2 Tests $FAILURES Failures 0 Ignored"
[ $FAILURES -eq 0 ] || { echo FAIL; exit 1; }
echo OK

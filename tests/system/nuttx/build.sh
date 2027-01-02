#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Build one of the system tests for NuttX.
#
# Usage: build.sh BOARD SUITE [BUILD_DIR [OPTION...]]
#
# BOARD is one of the firmware sample, or the name of a file in the configs directory. SUITE is the name of a test
# program in tests/system or in this directory, or "cli" for the end-to-end tests, tests/system/cli/test_cli.py. With
# "client_" before the name, such as "client_context", the test uses the client library and ocred. The options are the ones
# of the script of the firmware sample, for example "-c FILE".
#
# This uses the script of the firmware sample, and adds the tests and their options. With OCRE_TEST_COVERAGE=1, which is
# only for the simulator, the tests also write which lines they execute. Check tests/coverage/report.sh.

set -e

if [ $# -lt 2 ]; then
    echo "Usage: $0 BOARD SUITE [BUILD_DIR [OPTION...]]"
    exit 2
fi

BOARD="$1"
SUITE="$2"
BUILD_DIR="${3:-build}"
shift "$(($# > 3 ? 3 : $#))"

HERE="$(cd "$(dirname "$0")" && pwd)"

mkdir -p "$BUILD_DIR"

# These paths have no spaces, and also not the names of the images

if [ "$SUITE" = cli ]; then
    CONFIG=cli
    IMAGES=

    # The firmware trusts these authorities, which are new for each build directory. Each download reads all the
    # certificates, so the others test that Mbed TLS accepts the ones of a release.
    CERTIFICATES="$BUILD_DIR/certificates"
    [ -d "$CERTIFICATES" ] || "$HERE/../cli/test_cli.py" certificates "$CERTIFICATES"
    HTTPS="-t $CERTIFICATES/ec/ca.pem -t $CERTIFICATES/rsa/ca.der
        $(sed -n 's|^/|-t /|p' "$HERE/../../../src/samples/firmware/certificates.conf")"

    # The others download it. A real board could have no network.
    case "$BOARD" in
        sim | qemu-*)
            HTTPS="-c $HERE/../../../src/samples/firmware/nuttx/remote.conf -c $HERE/configs/remote.conf $HTTPS"
            [ "$BOARD" != sim ] || HTTPS="$HTTPS -c $HERE/configs/remote-sim.conf"
            ;;
        *)
            IMAGES="$BUILD_DIR/cli.tar"
            "$HERE/../cli/test_cli.py" image "$IMAGES"
            ;;
    esac
else
    HTTPS=
    CONFIG=suite
    IMAGES="return0 return1 sleep5_return0 print_args cat hello-world filesystem"

    OCRE_TEST_CLIENT=
    OCRE_PRELOAD_WITHOUT_DAEMON=1
    if [ "$SUITE" != "${SUITE#client_}" ]; then
        OCRE_TEST_CLIENT=1
        OCRE_PRELOAD_WITHOUT_DAEMON=
    fi
    SUITE="${SUITE#client_}"

    OCRE_TEST_SOURCE="$SUITE.c"
    [ ! -f "$HERE/$SUITE.c" ] || OCRE_TEST_SOURCE="nuttx/$SUITE.c"
    if [ ! -f "$HERE/../$OCRE_TEST_SOURCE" ]; then
        echo "Unknown suite: $SUITE"
        exit 2
    fi

    # The makefiles of the test and of the firmware use them. The objects of the previous suite have the same names.
    export OCRE_TEST_SOURCE OCRE_TEST_CLIENT OCRE_PRELOAD_WITHOUT_DAEMON
    rm -f "$BUILD_DIR/apps/testing/ocre/.built" "$BUILD_DIR"/apps/testing/ocre/suite.c*.o \
        "$BUILD_DIR"/apps/testing/ocre/main.c*.o "$BUILD_DIR/apps/examples/ocre_firmware/.built" \
        "$BUILD_DIR"/apps/examples/ocre_firmware/preload.c*.o "$BUILD_DIR/apps/system/ocre/.built" \
        "$BUILD_DIR"/apps/system/ocre/ocre/src/vfs/vfs.c*.o

    # The suite of the virtual files has its own programs, and tests the driver of the documentation
    if [ "$SUITE" = vfs ]; then
        cmake -S "$HERE/libc_apps" -B "$BUILD_DIR/libc_apps" > "$BUILD_DIR/libc_apps.log"
        IMAGES="$IMAGES $(cat "$BUILD_DIR/libc_apps/images.txt")"
        OCRE_TEST_EXAMPLES="$(cd "$BUILD_DIR/libc_apps/docs_examples" && pwd)"
        export OCRE_TEST_EXAMPLES
    fi

    # The unit tests replace some functions. The makefiles of NuttX only give this variable to the linker.
    if [ "$SUITE" = unit ]; then
        IMAGES=
        HTTPS="-c $HERE/../../../src/samples/firmware/nuttx/remote.conf -c $HERE/configs/unit.conf"
        [ ! -f "$HERE/configs/unit-$BOARD.conf" ] || HTTPS="$HTTPS -c $HERE/configs/unit-$BOARD.conf"
        OCRE_TEST_ROOT="$(cd "$HERE/../../.." && pwd)"
        EXTRA_LIBS="$("$HERE/../../unit/boards.py" linker-options nuttx)"
        # A thread that waits for a virtual file looks again by itself after this time. With one hour, a test does not end
        # if nothing wakes it up. Without this, it would only be slower.
        EXTRAFLAGS="-DOCRE_VFS_MAX_WAIT=3600000000000"
        export OCRE_TEST_ROOT EXTRA_LIBS EXTRAFLAGS
    fi
fi

[ -z "$OCRE_TEST_COVERAGE" ] || set -- "$@" -c "$HERE/configs/coverage.conf"
[ ! -f "$HERE/configs/$BOARD.conf" ] || set -- "$@" -c "$HERE/configs/$BOARD.conf"
for IMAGE in $IMAGES; do
    set -- "$@" -i "$IMAGE"
done

# The options of the caller have to be the last ones, because the last value of an option of NuttX is used
# shellcheck disable=SC2086 # these are several arguments
exec "$HERE/../../../src/samples/firmware/nuttx/build.sh" $HTTPS -c "$HERE/configs/$CONFIG.conf" -a "$HERE/apps" "$@" \
    "$BOARD" "$BUILD_DIR"

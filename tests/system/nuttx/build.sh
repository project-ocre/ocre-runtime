#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Build one of the system tests for NuttX.
#
# Usage: build.sh BOARD SUITE [BUILD_DIR]
#
# BOARD is the name of a file in the configs directory. SUITE is the name of a test program in tests/system or in this
# directory, or "cli" for the end-to-end tests, tests/system/cli/test_cli.py.
#
# The first time, it downloads NuttX. After that, only what changed is built again.

set -e

# They have to match, because they are developed together
NUTTX_COMMIT=9ce0720bab6a1258be2e5eaa812bab4df0294776
NUTTX_APPS_COMMIT=957fe41842e4178a7392f0ae54372069386f9661

IMAGES="blinky return0 return1 sleep5_return0 print_args cat hello-world filesystem"

if [ $# -lt 2 ]; then
    echo "Usage: $0 BOARD SUITE [BUILD_DIR]"
    exit 2
fi

BOARD="$1"
SUITE="$2"
BUILD_DIR="${3:-build}"

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
JOBS="${JOBS:-$(nproc)}"

SOURCE="$SUITE.c"
[ -f "$HERE/$SOURCE" ] && SOURCE="nuttx/$SOURCE"

if [ "$SUITE" = cli ]; then
    CONFIGS="common $BOARD cli"
    IMAGES="cli"
else
    CONFIGS="common $BOARD suite"
fi

if [ -f "$HERE/configs/$SUITE-$BOARD.conf" ]; then
    CONFIGS="$CONFIGS $SUITE-$BOARD"
else
    CONFIGS="$CONFIGS loopback"
fi

if [ ! -f "$HERE/configs/$BOARD.conf" ] || [ ! -f "$HERE/../$SOURCE" ]; then
    echo "Unknown board or suite: $BOARD $SUITE"
    exit 2
fi

# Without the submodules, the application downloads this version

if WAMR="$(git -C "$ROOT" rev-parse -q --verify :wasm-micro-runtime 2>/dev/null)"; then
    if ! grep -q "\"$WAMR\"" "$HERE/apps/system/ocre/Kconfig"; then
        echo "Set SYSTEM_OCRE_WAMR_VERSION to $WAMR in $HERE/apps/system/ocre/Kconfig"
        exit 1
    fi
fi

mkdir -p "$BUILD_DIR"
cd "$BUILD_DIR"

# NuttX

fetch() {
    if [ "$(git -C "$1" rev-parse HEAD 2>/dev/null)" != "$3" ]; then
        git init -q "$1"
        git -C "$1" fetch -q --depth 1 "$2" "$3"
        git -C "$1" checkout -q -f FETCH_HEAD
    fi
}

fetch nuttx https://github.com/apache/nuttx "$NUTTX_COMMIT"
fetch apps https://github.com/apache/nuttx-apps "$NUTTX_APPS_COMMIT"

# Bugs that are not fixed there yet

for REPOSITORY in nuttx apps; do
    if git -C "$REPOSITORY" diff --quiet; then
        git -C "$REPOSITORY" apply "$HERE/patches/$REPOSITORY"-*.patch
    fi
done

# Our applications. NuttX writes the objects next to the sources, so use a tree of symbolic links to them.

mkdir -p apps/system/ocre/ocre/.git
cp -rsf "$HERE/apps/." apps/
for DIR in src tests wasm-micro-runtime; do
    mkdir -p "apps/system/ocre/ocre/$DIR"
    cp -rsf "$ROOT/$DIR/." "apps/system/ocre/ocre/$DIR/"
done

# The files that do not exist anymore
find -L apps/system/ocre apps/testing/ocre -type l -exec rm {} +

# Images of the containers

if [ "$SUITE" = cli ]; then
    mkdir -p images/dist
    "$HERE/../cli/test_cli.py" image images/dist/cli.wasm
else
    cmake -S "$ROOT/ocre-sdk" -B images -DWAMR_ROOT="$ROOT/wasm-micro-runtime" > images.log
    # shellcheck disable=SC2086
    cmake --build images -- -j "$JOBS" $IMAGES >> images.log
fi

{
    echo '#include "tests.h"'
    for IMAGE in $IMAGES; do
        (cd images/dist && xxd -i "$IMAGE.wasm") | sed -e 's/^unsigned/static const unsigned/' -e '/_len = /d'
    done
    echo "const struct ocre_test_image ocre_test_images[] = {"
    for IMAGE in $IMAGES; do
        SYMBOL="$(echo "$IMAGE" | tr - _)_wasm"
        echo "	{\"$IMAGE.wasm\", $SYMBOL, sizeof($SYMBOL)},"
    done
    echo "	{0}};"
} > images.c.new
cmp -s images.c.new apps/testing/ocre/images.c || mv images.c.new apps/testing/ocre/images.c

# Configuration. If neither it nor the options that exist have changed, do not touch it, because NuttX would build
# everything again.

for CONFIG in $CONFIGS; do
    cat "$HERE/configs/$CONFIG.conf"
done > extra.conf.new
cat extra.conf.new "$HERE"/apps/*/ocre/Kconfig > configured.new

if [ ! -f nuttx/.config ] || ! cmp -s configured.new configured; then
    rm -f configured
    [ ! -f nuttx/.config ] || make -C nuttx distclean > configure.log
    (cd nuttx && ./tools/configure.sh -l "$BOARD:nsh" && cat ../extra.conf.new >> .config && make olddefconfig) \
        >> configure.log 2>&1
    grep '^CONFIG_\|^# CONFIG_.* is not set' extra.conf.new > expected.conf
    while IFS= read -r LINE; do
        NAME="$(echo "$LINE" | grep -o 'CONFIG_[A-Z0-9_]*')"
        if ! grep -qxF "$LINE" nuttx/.config && { [ "${LINE#\#}" = "$LINE" ] || grep -q "^$NAME=" nuttx/.config; }; then
            echo "NuttX did not accept: $LINE"
            exit 1
        fi
    done < expected.conf
    mv configured.new configured
fi

# Build. The object of the previous suite has the same name.

rm -f apps/testing/ocre/.built apps/testing/ocre/suite.c*.o
make -C nuttx -j "$JOBS" V=0 OCRE_TEST_SOURCE="$SOURCE"

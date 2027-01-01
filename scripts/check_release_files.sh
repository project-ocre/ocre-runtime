#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Check that a directory has all the files of a release, except for the checksums, and nothing else. They are described in
# docs/contributing/Release.md.
#
# Usage: check_release_files.sh DIRECTORY

set -e

if [ $# -ne 1 ]; then
    echo "Usage: $0 DIRECTORY"
    exit 2
fi

VERSION=$(sed -n 's/^#define OCRE_VERSION_STRING "\(.*\)"$/\1/p' "$(dirname "$0")/../src/common/version.h")

cd "$1"

EXPECTED=0
FAILED=0

# Exactly one file for each pattern
expect() {
    EXPECTED=$((EXPECTED + 1))

    if [ $# -ne 1 ] || [ ! -s "$1" ]; then
        echo "ERROR: missing, empty, or more than one: $*" >&2
        FAILED=1
    fi
}

expect "ocre-runtime-$VERSION.tar.gz"
# The archive of ocre-sdk will also be here

for FIRMWARE in zephyr-b_u585i_iot02a zephyr-pico_plus2_rp2350b_m33_0_w zephyr-esp32s3_devkitc_esp32s3_procpu \
    nuttx-pimoroni-pico-plus-2-w nuttx-esp32s3-devkit; do
    expect "ocre-firmware-$VERSION-$FIRMWARE.zip"
done

for PACKAGE in client server daemonless; do
    for ARCHITECTURE in amd64 arm64; do
        expect "ocre-${PACKAGE}_$VERSION-1_$ARCHITECTURE.deb"
        expect "ocre-${PACKAGE}_$VERSION-1_$ARCHITECTURE.deb.spdx.json"
    done

    for ARCHITECTURE in x86_64 aarch64; do
        # In the middle is the version of Fedora
        expect "ocre-$PACKAGE-$VERSION-1".*".$ARCHITECTURE.rpm"
        expect "ocre-$PACKAGE-$VERSION-1".*".$ARCHITECTURE.rpm.spdx.json"
    done
done

# Only public keys, so they are the same for all the processors, and have no SBOM
expect "ocre-keys_$VERSION-1_all.deb"
expect "ocre-keys-$VERSION-1".*".noarch.rpm"

FOUND=$(find . -type f | wc -l)

if [ "$FOUND" -ne "$EXPECTED" ]; then
    echo "ERROR: there are $((FOUND)) files, and not $EXPECTED:" >&2
    find . -type f >&2
    FAILED=1
fi

[ "$FAILED" -eq 0 ] || exit 1

echo "All the $EXPECTED files are there"

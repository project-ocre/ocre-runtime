#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Build the packages in a container of Docker, with the oldest distribution that they support. So they also work in the
# newer ones. The result is in build/packages.
#
# The manual pages are made first, in another container, because Sphinx needs a newer Python than these distributions
# have. They are the same for all the packages, and they are in build/man.
#
# Usage: build.sh deb|rpm [PLATFORM]
#
# PLATFORM is for Docker, such as linux/arm64. The default is the one of this computer.

set -e

case "$1" in
    deb)
        IMAGE=ubuntu:22.04
        ;;
    rpm)
        IMAGE=fedora:44
        ;;
    *)
        echo "Usage: $0 deb|rpm [PLATFORM]"
        exit 2
        ;;
esac

ROOT=$(cd "$(dirname "$0")/.." && pwd)

mkdir -p "$ROOT/build/packages" "$ROOT/build/man"

docker run --rm -v "$ROOT:/ocre:ro" -v "$ROOT/build/man:/man" -e "OWNER=$(id -u):$(id -g)" python:3.12-slim sh -c '
    set -e
    pip install --quiet --root-user-action ignore --disable-pip-version-check -r /ocre/docs/requirements.txt
    rm -rf /man/client /man/server /man/daemonless /man/sdk
    /ocre/docs/build_man.sh /man
    chown -R "$OWNER" /man'

exec docker run --rm ${2:+--platform "$2"} -v "$ROOT:/ocre:ro" -v "$ROOT/build/packages:/packages" \
    -v "$ROOT/build/man:/man:ro" -e "OWNER=$(id -u):$(id -g)" -e CMAKE_BUILD_PARALLEL_LEVEL "$IMAGE" \
    sh /ocre/packages/build_in_container.sh "$1"

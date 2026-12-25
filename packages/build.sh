#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Build the packages in a container of Docker, with the oldest distribution that they support. So they also work in the
# newer ones. The result is in build/packages.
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

mkdir -p "$ROOT/build/packages"

exec docker run --rm ${2:+--platform "$2"} -v "$ROOT:/ocre:ro" -v "$ROOT/build/packages:/packages" \
    -e "OWNER=$(id -u):$(id -g)" -e CMAKE_BUILD_PARALLEL_LEVEL "$IMAGE" sh /ocre/packages/build_in_container.sh "$1"

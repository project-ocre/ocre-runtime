#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Used by build.sh. It installs what is needed, so do not run it in your computer.

set -e

case "$1" in
    deb)
        export DEBIAN_FRONTEND=noninteractive
        apt-get update
        apt-get install -y --no-install-recommends build-essential ca-certificates cmake dpkg-dev file git \
            libcurl4-openssl-dev
        GENERATOR=DEB
        ;;
    rpm)
        dnf install -y --setopt=install_weak_deps=False cmake gcc gcc-c++ git libcurl-devel make rpm-build \
            systemd-rpm-macros
        GENERATOR=RPM
        ;;
esac

# The build of the runtime engine writes to the directory with the source, so use a copy
mkdir /source
tar -C /ocre --exclude=./build -cf - . | tar -C /source -xf -

# The files belong to another user
git config --global --add safe.directory '*'

cmake -S /source -B /build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DOCRE_SYSTEM_PATHS=ON
CMAKE_BUILD_PARALLEL_LEVEL="${CMAKE_BUILD_PARALLEL_LEVEL:-$(nproc)}" cmake --build /build --target ocred ocre_cli ocre

cd /build
cpack -G "$GENERATOR" -B /build/packages

cp /build/packages/*."$1" /packages
chown -R "$OWNER" /packages
ls -l /packages

#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Used by build.sh. It installs what is needed, so do not run it in your computer.

set -e

install_deb() {
    apt-get update && apt-get install -y --no-install-recommends build-essential ca-certificates cmake dpkg-dev file git \
        libcurl4-openssl-dev libssl-dev python3
}

install_rpm() {
    dnf install -y --setopt=install_weak_deps=False "$@" cmake gcc gcc-c++ git libcurl-devel make openssl-devel python3 \
        rpm-build systemd-rpm-macros
}

# Sometimes, a mirror of the distribution has a wrong file, or does not answer. Later, there can be another mirror.
case "$1" in
    deb)
        export DEBIAN_FRONTEND=noninteractive
        install_deb || { sleep 10 && apt-get clean && install_deb; } || { sleep 30 && apt-get clean && install_deb; }
        GENERATOR=DEB
        ;;
    rpm)
        # The last time, use the main server of Fedora, and not the list of the mirrors
        FEDORA=https://dl.fedoraproject.org/pub/fedora/linux
        install_rpm || { sleep 10 && dnf clean all && install_rpm; } || {
            sleep 30 && dnf clean all && install_rpm --repo=fedora --repo=updates \
                --setopt=fedora.metalink= --setopt="fedora.baseurl=$FEDORA/releases/\$releasever/Everything/\$basearch/os/" \
                --setopt=updates.metalink= --setopt="updates.baseurl=$FEDORA/updates/\$releasever/Everything/\$basearch/"
        }
        GENERATOR=RPM
        ;;
esac

# The build of the runtime engine writes to the directory with the source, so use a copy
mkdir /source
tar -C /ocre --exclude=./build -cf /source.tar .
tar -C /source -xf /source.tar
rm /source.tar

# The files belong to another user
git config --global --add safe.directory '*'

# Only the commit of a release has its version in the changelog. The others are before it, also for apt and dnf.
VERSION=$(sed -n 's/.*OCRE_VERSION_STRING "\(.*\)"/\1/p' /source/src/common/version.h)
if ! grep -qF "## [$VERSION]" /source/CHANGELOG.md; then
    VERSION="$VERSION~git$(TZ=UTC git -C /source log -1 --date=format-local:%Y%m%d%H%M --format=%cd).$(
        git -C /source rev-parse --short HEAD)"
fi

cmake -S /source -B /build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DOCRE_SYSTEM_PATHS=ON \
    -DOCRE_SBOM=ON -DOCRE_MAN_DIR=/man "-DOCRE_PACKAGE_VERSION=$VERSION"
CMAKE_BUILD_PARALLEL_LEVEL="${CMAKE_BUILD_PARALLEL_LEVEL:-$(nproc)}" cmake --build /build --target ocred ocre_cli ocre

cd /build
cpack -G "$GENERATOR" -B /build/packages

# What is in each package, and with which license. ocre-keys has no program.
create_sbom() {
    PACKAGE=$(ls "packages/$1"[-_][0-9]*."$FORMAT")
    NAME="$1"
    shift
    python3 -B /source/scripts/sbom/linux.py --build /build --name "$NAME" --package "$PACKAGE" \
        --output "$PACKAGE.spdx.json" "$@"
}

FORMAT="$1"
create_sbom ocre-client src/programs/daemon/ocre
create_sbom ocre-server src/programs/daemon/ocred/ocred
create_sbom ocre-daemonless src/programs/daemonless/ocre
python3 -B /source/scripts/sbom/check.py packages/*.spdx.json

cp /build/packages/*."$1" /build/packages/*.spdx.json /packages
chown -R "$OWNER" /packages
ls -l /packages

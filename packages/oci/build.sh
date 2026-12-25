#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Build the OCI image. It is only in this computer, and nothing is published.
#
# Usage: build.sh TAG [PLATFORM]
#
# TAG is the name of the image, such as ocre:test. PLATFORM is for example linux/arm64. The default is the one of this
# computer.
#
# This uses Docker, or Podman if there is no Docker. To choose another program with the same commands, set
# CONTAINER_ENGINE.

set -e

if [ $# -lt 1 ] || [ $# -gt 2 ]; then
    echo "Usage: $0 TAG [PLATFORM]"
    exit 2
fi

ROOT=$(cd "$(dirname "$0")/../.." && pwd)

VERSION=$(sed -n 's/^#define OCRE_VERSION_STRING "\(.*\)"$/\1/p' "$ROOT/src/common/version.h")

# The archive with the source code of a release is not a repository, but has the commit in a file
if [ -e "$ROOT/.git" ]; then
    COMMIT_ID=$(git -C "$ROOT" describe --always --abbrev=40 --exclude='*' --dirty)
else
    COMMIT_ID=$(sed -n 's/^#define GIT_COMMIT_ID "\(.*\)"$/\1/p' "$ROOT/src/common/commit_id.h")
fi

if [ -z "$CONTAINER_ENGINE" ]; then
    CONTAINER_ENGINE=$(command -v docker || command -v podman) || {
        echo "Docker or Podman is necessary"
        exit 1
    }
fi

exec "$CONTAINER_ENGINE" build ${2:+--platform "$2"} -f "$ROOT/packages/oci/Containerfile" -t "$1" \
    --build-arg "VERSION=$VERSION" --build-arg "COMMIT_ID=$COMMIT_ID" \
    --build-arg "CREATED=$(date -u +%Y-%m-%dT%H:%M:%SZ)" "$ROOT"

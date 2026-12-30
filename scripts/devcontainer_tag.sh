#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Decide which image of a Devcontainer the workflows use, and if they have to build it first.
#
# Usage: devcontainer_tag.sh IMAGE FILE...
#
# FILE is everything that the image is built from. It writes these lines, for $GITHUB_OUTPUT:
#
#   tag=TAG      the tag of the image to use
#   files=TAG    the tag for the image of these files
#   build=true   if it has to be built first, or build=false
#
# The images of the main branch have the hash of their files as the tag. So it does not matter which run builds an image,
# or if a run was cancelled: the next one sees that the image is missing. All the other branches use the same image if
# their files are the same. Otherwise, they build one with the commit as its tag, which nobody else uses.
#
# Whoever starts the workflow by hand gets a new image, with the number of the run as its tag. On the main branch,
# devcontainer_publish.sh gives it the tag of the files after the tests. So if it does not work, the others still have the
# old one.

set -e

if [ $# -lt 2 ] || [ -z "$GITHUB_REF" ] || [ -z "$GITHUB_SHA" ] || [ -z "$GITHUB_EVENT_NAME" ] ||
    [ -z "$GITHUB_RUN_ID" ]; then
    echo "Usage: $0 IMAGE FILE... (with GITHUB_REF, GITHUB_SHA, GITHUB_EVENT_NAME and GITHUB_RUN_ID)" >&2
    exit 2
fi

IMAGE="$1"
shift

for FILE in "$@"; do
    [ -f "$FILE" ] || { echo "ERROR: there is no file $FILE" >&2; exit 1; }
done

HASH="files-$(sha256sum -- "$@" | sha256sum | cut -c 1-32)"

command -v docker > /dev/null || { echo "ERROR: there is no docker" >&2; exit 1; }

BUILD=true
if [ "$GITHUB_EVENT_NAME" != "workflow_dispatch" ]; then
    if ANSWER=$(docker manifest inspect "$IMAGE:$HASH" 2>&1); then
        BUILD=false
    elif ! echo "$ANSWER" | grep -qiE "manifest unknown|no such manifest|name unknown|^denied: "; then
        # Nobody knows if the image is there: the registry does not answer, or docker does not work. "denied: " is from
        # the registry, which can also say this if there is no such image. "permission denied" is from this computer.
        echo "$ANSWER" >&2
        exit 1
    fi
fi

if [ "$GITHUB_EVENT_NAME" = "workflow_dispatch" ]; then
    echo "tag=run-$GITHUB_RUN_ID"
elif [ "$BUILD" = false ] || [ "$GITHUB_REF" = "refs/heads/main" ]; then
    echo "tag=$HASH"
else
    echo "tag=$GITHUB_SHA"
fi
echo "files=$HASH"
echo "build=$BUILD"

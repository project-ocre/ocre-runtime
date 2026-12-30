#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Create the archive with the source code of a release.
#
# Usage: source_archive.sh OUTPUT_DIRECTORY
#
# The archives that GitHub creates do not have the submodules, and nothing can be built without them. This one has them,
# and also the commit ID, because it is not a git repository. It needs GNU tar, and a clean checkout with all the
# submodules. The same commit always gives the same file.

set -e

if [ $# -ne 1 ]; then
    echo "Usage: $0 OUTPUT_DIRECTORY"
    exit 2
fi

mkdir -p "$1"
OUTPUT=$(cd "$1" && pwd)

cd "$(dirname "$0")/.."

if [ -n "$(git status --porcelain)" ]; then
    echo "ERROR: There are changes that are not committed" >&2
    git status --short >&2
    exit 1
fi

if git submodule status --recursive | grep -q '^-'; then
    echo "ERROR: Get the submodules first: git submodule update --init --recursive" >&2
    exit 1
fi

VERSION=$(sed -n 's/^#define OCRE_VERSION_STRING "\(.*\)"$/\1/p' src/common/version.h)
NAME="ocre-runtime-$VERSION"

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

mkdir "$TMP/$NAME"
git archive HEAD | tar -x -C "$TMP/$NAME"

# $displaypath and $sha1 are set by git for each submodule
# shellcheck disable=SC2016
DESTINATION="$TMP/$NAME" git submodule --quiet foreach --recursive \
    'mkdir -p "$DESTINATION/$displaypath" && git archive "$sha1" | tar -x -C "$DESTINATION/$displaypath"'

cat > "$TMP/$NAME/src/common/commit_id.h" << END
/* Auto-generated file. DO NOT EDIT */
#define GIT_COMMIT_ID "$(git rev-parse HEAD)"
END

# The permissions depend on the user and on the umask, so set them too
tar -c -C "$TMP" --sort=name --owner=0 --group=0 --numeric-owner --mode=u=rwX,go=rX \
    --mtime="@$(git log -1 --format=%ct)" -f "$TMP/archive.tar" "$NAME"
gzip -n -9 < "$TMP/archive.tar" > "$OUTPUT/$NAME.tar.gz"

echo "$OUTPUT/$NAME.tar.gz"

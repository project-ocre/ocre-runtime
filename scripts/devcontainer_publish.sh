#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Give the image of a Devcontainer the tags that others use, after the tests on the main branch have passed with it.
#
# Usage: devcontainer_publish.sh IMAGE TAG FILES
#
# TAG and FILES are "tag" and "files" from devcontainer_tag.sh. They are different if somebody has built the image by hand.

set -e

if [ $# -ne 3 ] || [ -z "$2" ] || [ -z "$3" ] || [ -z "$GITHUB_REPOSITORY" ] || [ -z "$GITHUB_SHA" ]; then
    echo "Usage: $0 IMAGE TAG FILES (with GITHUB_REPOSITORY and GITHUB_SHA)" >&2
    exit 2
fi

# "Re-run all jobs" also works for an old run. Its image must not replace a newer one. The runs of the main branch wait
# for each other, so the first attempt is always the newest.
if [ "${GITHUB_RUN_ATTEMPT:-1}" -gt 1 ]; then
    HEAD=$(gh api "repos/$GITHUB_REPOSITORY/commits/main" --jq .sha)
    if [ "$HEAD" != "$GITHUB_SHA" ]; then
        echo "$1 keeps its tags, because this is not the newest commit of the main branch."
        exit 0
    fi
fi

set -- "$1" "$2" "$3" -t "$1:latest"
if [ "$2" != "$3" ]; then
    set -- "$@" -t "$1:$3"
fi

SOURCE="$1:$2"
shift 3
docker buildx imagetools create "$@" "$SOURCE"

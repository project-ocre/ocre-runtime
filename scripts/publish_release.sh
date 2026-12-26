#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Publish the draft of a release, if its tag is correct.
#
# Usage: publish_release.sh OWNER/REPOSITORY TAG
#
# The tag must be signed, and GitHub must know the key. It must also be on the commit that was tested for the draft. If the
# release is already public, it only checks this. It needs the GitHub CLI, with permission to write to the repository.

set -e

if [ $# -ne 2 ]; then
    echo "Usage: $0 OWNER/REPOSITORY TAG"
    exit 2
fi

REPOSITORY="$1"
TAG="$2"

fail() {
    echo "ERROR: $1" >&2
    exit 1
}

case "$TAG" in
    v[0-9]*) ;;
    *) fail "'$TAG' is not the tag of a version" ;;
esac

# A tag without a signature or a message is only a name for a commit
TAG_OBJECT=$(gh api "repos/$REPOSITORY/git/ref/tags/$TAG" --jq 'select(.object.type == "tag") | .object.sha')
[ -n "$TAG_OBJECT" ] || fail "The tag '$TAG' is not signed. Create it with 'git tag -s'"

VERIFIED=$(gh api "repos/$REPOSITORY/git/tags/$TAG_OBJECT" --jq '.verification.verified')
if [ "$VERIFIED" != "true" ]; then
    REASON=$(gh api "repos/$REPOSITORY/git/tags/$TAG_OBJECT" --jq '.verification.reason')
    fail "GitHub cannot verify the signature of the tag '$TAG': $REASON"
fi

COMMIT=$(gh api "repos/$REPOSITORY/git/tags/$TAG_OBJECT" --jq '.object.sha')

RELEASE=$(gh api --paginate "repos/$REPOSITORY/releases" --jq ".[] | select(.tag_name == \"$TAG\") | .id")
[ -n "$RELEASE" ] || fail "There is no draft for '$TAG'. Start the workflow 'Release' first"
[ "$(echo "$RELEASE" | wc -l)" -eq 1 ] || fail "There is more than one release or draft for '$TAG'. Delete the wrong drafts"

TESTED=$(gh api "repos/$REPOSITORY/releases/$RELEASE" --jq '.target_commitish')
[ "$COMMIT" = "$TESTED" ] || fail "The tag '$TAG' is on the commit $COMMIT, but the release was made from $TESTED"

DRAFT=$(gh api "repos/$REPOSITORY/releases/$RELEASE" --jq '.draft')
if [ "$DRAFT" = "false" ]; then
    echo "The release is already public"
else
    gh api --method PATCH "repos/$REPOSITORY/releases/$RELEASE" -F draft=false --jq '.html_url'
fi

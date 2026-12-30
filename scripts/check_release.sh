#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Check that everything is ready for a release, and write its notes.
#
# Usage: check_release.sh [NOTES_FILE]
#
# CHANGELOG.md must have a section for the version in src/common/version.h, with a date, and nothing left in the one of
# the changes that are not released. The notes are the section of the version, and where to get Ocre. The application for
# NuttX must download the sources of this version.
#
# The version must be new: there must be no tag for it in the remote repository "origin".

set -e

if [ $# -gt 1 ]; then
    echo "Usage: $0 [NOTES_FILE]"
    exit 2
fi

NOTES="${1:-/dev/null}"

cd "$(dirname "$0")/.."

fail() {
    echo "ERROR: $1" >&2
    exit 1
}

VERSION=$(sed -n 's/^#define OCRE_VERSION_STRING "\(.*\)"$/\1/p' src/common/version.h)

echo "$VERSION" | grep -Eq '^(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)$' ||
    fail "The version in src/common/version.h is not MAJOR.MINOR.PATCH: '$VERSION'"

TAGS=$(git ls-remote --tags origin "refs/tags/v$VERSION") || fail "Failed to get the tags of the repository"

[ -z "$TAGS" ] || fail "There is already a tag 'v$VERSION'. Change the version in src/common/version.h"

# Print the text of a section, without its title and without empty lines at the beginning and at the end
section() {
    awk -v title="## [$1]" '
        /^## \[/ { found = index($0, title) == 1; next }
        found && /^\[[^]]*\]: / { found = 0 }
        found { text = text $0 "\n" }
        END { sub(/^\n+/, "", text); sub(/\n+$/, "", text); if (text != "") print text }
    ' CHANGELOG.md
}

DATE="[0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9]"

grep -q "^## \[$(echo "$VERSION" | sed 's/\./\\./g')\] - $DATE\$" CHANGELOG.md ||
    fail "CHANGELOG.md has no section '## [$VERSION] - YYYY-MM-DD'"

[ -z "$(section Unreleased)" ] || fail "CHANGELOG.md still has changes in the section 'Unreleased'"

[ -n "$(section "$VERSION")" ] || fail "The section of $VERSION in CHANGELOG.md is empty"

grep -A 2 '^config SYSTEM_OCRE_VERSION$' nuttx/ocre/Kconfig | grep -qxF "	default \"v$VERSION\"" ||
    fail "The default of SYSTEM_OCRE_VERSION in nuttx/ocre/Kconfig is not 'v$VERSION'"

REPOSITORY="${GITHUB_REPOSITORY:-project-ocre/ocre-runtime}"
URL="https://github.com/$REPOSITORY/blob/v$VERSION"

{
    # The links to files of the repository do not work in the page of a release
    section "$VERSION" | sed "s,](\([^):#][^):]*\)),]($URL/\1),g"
    cat << END

### How to get it

- **Linux:** the packages below, for [Debian, Ubuntu, Raspberry Pi OS and Fedora]($URL/docs/using/Packages.md#install).
- **Docker and Podman:** the [OCI image]($URL/docs/using/OciImage.md) \`ghcr.io/$REPOSITORY/ocre:$VERSION\`.
- **Boards:** the archives \`ocre-firmware-...\` below, for Zephyr and NuttX. Each one has a \`README.txt\` that explains how to flash it.
- **Source code:** \`ocre-runtime-$VERSION.tar.gz\`. The archives with the name "Source code" are not complete.

\`SHA256SUMS\` has the checksums of the files.
END
} > "$NOTES"

echo "Ready to release $VERSION"

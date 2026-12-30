#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Make the manual pages of the packages for Linux, and the one of ocre-image, from the Markdown files. This needs Sphinx:
# check RenderDocs.md. The result is in OUTPUT/client, OUTPUT/server and OUTPUT/daemonless, one directory for each
# package, and in OUTPUT/sdk.
#
# Usage: build_man.sh OUTPUT

set -e

if [ $# != 1 ]; then
    echo "Usage: $0 OUTPUT"
    exit 2
fi

OUTPUT="$1"
DOCS=$(cd "$(dirname "$0")" && pwd)

# Sphinx keeps what it has read in the doctrees. They are different for each mode, and nobody needs them later.
DOCTREES=$(mktemp -d)
trap 'rm -rf "$DOCTREES"' EXIT

# Usage: build MODE DIRECTORY
build() {
    sphinx-build -b man -t man -t "$1" -W --keep-going -q -d "$DOCTREES/$1" "$DOCS" "$OUTPUT/$2"
}

# The pages of the daemon and of its command are made together, because they name each other
build daemon client
mkdir -p "$OUTPUT/server"
mv "$OUTPUT/client/ocred.8" "$OUTPUT/server"

build daemonless daemonless
build sdk sdk

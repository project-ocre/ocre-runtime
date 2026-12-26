#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Make the manual pages of the packages for Linux from the Markdown files of this directory. This needs Sphinx: check
# RenderDocs.md. The result is in OUTPUT/daemon and OUTPUT/daemonless, one directory for each package.
#
# Usage: build_man.sh OUTPUT

set -e

if [ $# != 1 ]; then
    echo "Usage: $0 OUTPUT"
    exit 2
fi

DOCS=$(cd "$(dirname "$0")" && pwd)

# Sphinx keeps what it has read in the doctrees. They are different for each package, and nobody needs them later.
DOCTREES=$(mktemp -d)
trap 'rm -rf "$DOCTREES"' EXIT

for PACKAGE in daemon daemonless; do
    sphinx-build -b man -t man -t "$PACKAGE" -W --keep-going -q -d "$DOCTREES/$PACKAGE" "$DOCS" "$1/$PACKAGE"
done

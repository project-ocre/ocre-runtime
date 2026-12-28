#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Build the demo sample for NuttX. Check docs/building/samples/demo.md.
#
# Usage: build.sh [OPTION...] BOARD [BUILD_DIR]
#
# This uses the script of the firmware sample, which has the boards and the options. It adds the program of this sample,
# its options, and the images that it runs.

HERE="$(cd "$(dirname "$0")" && pwd)"

# The list is the one of the other systems. These names have no spaces.
IMAGES="$(sed -n 's/^ *"\(.*\)\.wasm"$/-i \1/p' "$HERE/../demo_containers.cmake")"

# shellcheck disable=SC2086 # these are several arguments
exec "$HERE/../../firmware/nuttx/build.sh" -a "$HERE/apps" -c "$HERE/prj.conf" $IMAGES "$@"

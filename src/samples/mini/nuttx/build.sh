#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Build the mini sample for NuttX. Check docs/building/samples/mini.md.
#
# Usage: build.sh [OPTION...] BOARD [BUILD_DIR]
#
# This uses the script of the firmware sample, which has the boards and the options. It adds the program of this sample
# and its options. With OCRE_INPUT_FILE=/absolute/path/of/an/image, the program has another image.

HERE="$(cd "$(dirname "$0")" && pwd)"

exec "$HERE/../../firmware/nuttx/build.sh" -a "$HERE/apps" -c "$HERE/prj.conf" "$@"

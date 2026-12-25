# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# build.sh includes this file
# shellcheck shell=sh disable=SC2154

# The firmware of the Wi-Fi chip. It is the same one as for Zephyr, so west.yml has the version.

add_options() {
    CYW43_COMMIT="$(sed -n '/name: cyw43-driver/,/url:/s/.*revision: \([0-9a-f]*\).*/\1/p' "$ROOT/west.yml")"
    fetch "$BUILD_DIR/cyw43-driver" https://github.com/georgerobotics/cyw43-driver "$CYW43_COMMIT"
    python3 "$HERE/tools/cyw43439.py" "$BUILD_DIR/cyw43-driver/firmware/w43439A0_7_95_49_00_combined.h" \
        "$BUILD_DIR/cyw43439.bin"
    echo "CONFIG_CYW43439_FIRMWARE_BIN_PATH=\"$BUILD_DIR/cyw43439.bin\"" >> "$BUILD_DIR/extra.conf"
}

finish() {
    cp nuttx/nuttx.hex firmware/
    python3 "$HERE/tools/uf2.py" nuttx/nuttx.bin firmware/nuttx.uf2
    # Everybody who gets the firmware also has to get this
    cp "$HERE/../zephyr/cyw43439/LICENCE.cypress" firmware/
}

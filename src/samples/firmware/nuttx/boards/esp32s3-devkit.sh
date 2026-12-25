# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# build.sh includes this file
# shellcheck shell=sh disable=SC2154

# NuttX would download the complete history of this repository, which is large

prepare_sources() {
    HAL="$BUILD_DIR/nuttx/arch/xtensa/src/esp32s3"
    fetch "$HAL/esp-hal-3rdparty" https://github.com/espressif/esp-hal-3rdparty \
        "$(sed -n 's/^\tESP_HAL_3RDPARTY_VERSION = //p' "$HAL/Make.defs")"
}

finish() {
    cp nuttx/nuttx.bin firmware/
    # Everybody who gets the firmware also has to get the license of the libraries for Wi-Fi
    cp nuttx/arch/xtensa/src/esp32s3/esp-hal-3rdparty/components/esp_wifi/lib/LICENSE firmware/LICENSE-espressif.txt
}

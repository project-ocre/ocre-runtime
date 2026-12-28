#!/bin/sh
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

# Create a GPIO chip that is only in the kernel, for the tests of the driver "gpio" on Linux, or remove it:
#
#   sudo tests/system/cli/gpio_sim.sh create|remove
#
# test_cli.py uses it if it is there, and never another chip. All the users can use its pins, and change ocre-sw0.

set -e

CONFIG=/sys/kernel/config
CHIP=$CONFIG/gpio-sim/ocre-test
NAMES="ocre-led0 ocre-sw0"

remove() {
    [ -d $CHIP ] || return 0
    echo 0 > $CHIP/live
    rmdir $CHIP/bank0/line* $CHIP/bank0 $CHIP
}

case "$1" in
create)
    remove
    modprobe gpio-sim
    mountpoint -q $CONFIG || mount -t configfs none $CONFIG
    mkdir -p $CHIP/bank0
    echo 8 > $CHIP/bank0/num_lines
    echo ocre-test > $CHIP/bank0/label
    line=0
    for name in $NAMES; do
        mkdir $CHIP/bank0/line$line
        echo "$name" > $CHIP/bank0/line$line/name
        line=$((line + 1))
    done
    echo 1 > $CHIP/live
    device=/dev/$(cat $CHIP/bank0/chip_name)
    # udev can change it after it was created
    if command -v udevadm > /dev/null; then
        udevadm settle
    fi
    chmod 666 "$device" "/sys/devices/platform/$(cat $CHIP/dev_name)/$(basename "$device")"/sim_gpio1/pull
    echo "$device"
    ;;
remove)
    remove
    ;;
*)
    echo "Usage: $0 create|remove" >&2
    exit 1
    ;;
esac

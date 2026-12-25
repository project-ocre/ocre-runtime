#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Convert the firmware of the Wi-Fi chip CYW43439 to the file that NuttX needs.

Usage: cyw43439.py HEADER FILE

The header is firmware/w43439A0_7_95_49_00_combined.h of github.com/georgerobotics/cyw43-driver.
"""

import re
import sys

# This is also CONFIG_CYW43439_FIRMWARE_LEN of NuttX
FIRMWARE_SIZE = 224190


def main():
    with open(sys.argv[1], encoding="utf-8") as f:
        text = f.read()
    arrays = [bytes.fromhex("".join(re.findall(r"0x([0-9a-fA-F]{2})\b", array)))
              for array in re.findall(r"= *\{([^}]*)\}", text)]
    # The firmware, and the limits of the radio in each country
    if len(arrays) != 2 or len(arrays[0]) != FIRMWARE_SIZE:
        sys.exit(f"{sys.argv[1]} is not the expected firmware")
    with open(sys.argv[2], "wb") as f:
        f.write(arrays[0].ljust((FIRMWARE_SIZE + 255) // 256 * 256, b"\0"))
        f.write(arrays[1])


if __name__ == "__main__":
    main()

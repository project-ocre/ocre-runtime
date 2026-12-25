#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Convert a firmware for the RP2350 to a file for its bootloader on USB.

Usage: uf2.py FIRMWARE.bin FIRMWARE.uf2

The format is described in https://github.com/microsoft/uf2.
"""

import struct
import sys

FLASH = 0x10000000
FAMILY = 0xE48BFF59  # For the Arm cores, in the secure state
BLOCK = 256

HAS_FAMILY = 0x2000


def main():
    with open(sys.argv[1], "rb") as f:
        data = f.read()
    count = (len(data) + BLOCK - 1) // BLOCK
    with open(sys.argv[2], "wb") as f:
        for i in range(count):
            block = data[i * BLOCK:(i + 1) * BLOCK]
            f.write(struct.pack("<8I476sI", 0x0A324655, 0x9E5D5157, HAS_FAMILY, FLASH + i * BLOCK, BLOCK, i, count,
                                FAMILY, block, 0x0AB16F30))


if __name__ == "__main__":
    main()

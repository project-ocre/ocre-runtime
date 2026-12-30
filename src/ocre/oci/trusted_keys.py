#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Write the public keys that sign the images as the content of an array in C.

Usage: trusted_keys.py OUTPUT [FILE...]

Each file has any number of public keys of the type ECDSA P-256, in the PEM
format. The result is a string with all of them, which is empty if there are
no files. A file with a private key is an error, because it is a mistake that
is hard to correct later.
"""

import base64
import binascii
import pathlib
import re
import sys

BLOCK = re.compile(
    "-----BEGIN ([A-Z0-9 ]+)-----(.*?)-----END \\1-----", re.DOTALL)
# The type of the key, and that both numbers are there
HEADER = bytes.fromhex(
    "3059301306072a8648ce3d020106082a8648ce3d03010703420004")
SIZE = len(HEADER) + 64
PRIME = 2**256 - 2**224 + 2**192 + 2**96 - 1
B = 0x5ac635d8aa3a93e7b3ebbd55769886bc651d06b0cc53b0f63bce3c3e27d2604b


def is_key(data):
    if len(data) != SIZE or not data.startswith(HEADER):
        return False
    x, y = (int.from_bytes(data[start:start + 32], "big")
            for start in (len(HEADER), len(HEADER) + 32))
    return x < PRIME and y < PRIME and (y * y - x * x * x + 3 * x - B) % PRIME == 0


def read_keys(path):
    content = pathlib.Path(path).read_text(encoding="latin-1")
    blocks = BLOCK.findall(content)
    if any("PRIVATE" in kind for kind, _ in blocks):
        sys.exit(
            f"{path}: this is a private key. Keep it secret, and give the public one")
    keys = []
    # A file that was cut off has the beginning of one more
    if len(blocks) != content.count("-----BEGIN "):
        blocks = []
    for kind, text in blocks:
        try:
            data = base64.b64decode("".join(text.split()), validate=True)
        except binascii.Error:
            data = b""
        if kind != "PUBLIC KEY" or not is_key(data):
            keys = []
            break
        keys.append(data)
    if not keys:
        sys.exit(
            f"{path}: this is not a public key of the type ECDSA P-256 in the PEM format")
    return keys


def main():
    text = "".join(f"-----BEGIN PUBLIC KEY-----\n{base64.b64encode(key).decode()}\n-----END PUBLIC KEY-----\n"
                   for path in sys.argv[2:] for key in read_keys(path))
    pathlib.Path(sys.argv[1]).write_text("".join(f"0x{byte:02x},\n" for byte in text.encode() + b"\0"),
                                         encoding="ascii")


if __name__ == "__main__":
    main()

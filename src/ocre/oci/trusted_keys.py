#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Write the public keys that sign the images as the content of an array in C.

Usage: trusted_keys.py OUTPUT TYPES [FILE...]

TYPES are the types of keys that the firmware can check, "P-384 P-521" or only
one of them. It is empty if the firmware cannot check any signatures.

Each file has any number of public keys of the type ECDSA P-384 or P-521, in
the PEM format. The result is a string with all of them, which is empty if
there are no files. A file with a private key is an error, because it is a
mistake that is hard to correct later.
"""

import base64
import binascii
import pathlib
import re
import sys

BLOCK = re.compile(
    "-----BEGIN ([A-Z0-9 ]+)-----(.*?)-----END \\1-----", re.DOTALL)

# For each type: what is before the numbers X and Y of a key, and the bytes of each number
FORMATS = {
    "P-256": (bytes.fromhex("3059301306072a8648ce3d020106082a8648ce3d03010703420004"), 32),
    "P-384": (bytes.fromhex("3076301006072a8648ce3d020106052b8104002203620004"), 48),
    "P-521": (bytes.fromhex("30819b301006072a8648ce3d020106052b810400230381860004"), 66),
}

# The prime number of each curve, and b in its formula: y^2 = x^3 - 3x + b
CURVES = {
    "P-384": (2**384 - 2**128 - 2**96 + 2**32 - 1,
              int("b3312fa7e23ee7e4988e056be3f82d19181d9c6efe8141120314088f5013875a"
                  "c656398d8a2ed19d2a85c8edd3ec2aef", 16)),
    "P-521": (2**521 - 1,
              int("0051953eb9618e1c9a1f929a21a0b68540eea2da725b99b315f3b8b489918ef1"
                  "09e156193951ec7e937b1652c0bd3bb1bf073573df883d2c34f1ef451fd46b50"
                  "3f00", 16)),
}


def find_type(data):
    """The type of a key, or None if this is not a key of one of these types"""
    for name, (header, size) in FORMATS.items():
        if data.startswith(header) and len(data) == len(header) + 2 * size:
            x, y = (int.from_bytes(data[start:start + size], "big")
                    for start in (len(header), len(header) + size))
            prime, b = CURVES.get(name, (None, None))
            if not prime or (x < prime and y < prime and (y * y - x * x * x + 3 * x - b) % prime == 0):
                return name
    return None


def read_keys(path, types):
    content = pathlib.Path(path).read_text(encoding="latin-1")
    blocks = BLOCK.findall(content)
    if any("PRIVATE" in kind for kind, _ in blocks):
        sys.exit(
            f"{path}: this is a private key. Keep it secret, and give the public one")
    right_types = " or ".join(types)
    keys = []
    # A file that was cut off has the beginning of one more
    if len(blocks) != content.count("-----BEGIN "):
        blocks = []
    for kind, text in blocks:
        try:
            data = base64.b64decode("".join(text.split()), validate=True)
        except binascii.Error:
            data = b""
        name = find_type(data) if kind == "PUBLIC KEY" else None
        if not name:
            keys = []
            break
        if name not in types:
            option = "CONFIG_OCRE_SIGNATURE_" + name.replace("-", "")
            enable = f", or enable {option}" if name in CURVES else ""
            sys.exit(
                f"{path}: this is a key of the type ECDSA {name}, "
                "which this firmware does not accept. "
                f"Use one of the type {right_types}{enable}. "
                "To create one: openssl genpkey -algorithm EC "
                f"-pkeyopt ec_paramgen_curve:{types[0]} "
                "-pkeyopt ec_param_enc:named_curve -aes256 -out release.key")
        keys.append(data)
    if not keys:
        sys.exit(
            f"{path}: this is not a public key of the type ECDSA {right_types} in the PEM format")
    return keys


def main():
    types = sys.argv[2].split()
    files = sys.argv[3:]
    if files and not types:
        sys.exit(f"{files[0]}: this firmware cannot check signatures, so it cannot use a key. Enable "
                 "CONFIG_OCRE_SIGNATURE_P384 or CONFIG_OCRE_SIGNATURE_P521")
    text = "".join(f"-----BEGIN PUBLIC KEY-----\n{base64.b64encode(key).decode()}\n-----END PUBLIC KEY-----\n"
                   for path in files for key in read_keys(path, types))
    pathlib.Path(sys.argv[1]).write_text("".join(f"0x{byte:02x},\n" for byte in text.encode() + b"\0"),
                                         encoding="ascii")


if __name__ == "__main__":
    main()

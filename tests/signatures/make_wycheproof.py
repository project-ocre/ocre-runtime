#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Take the signatures of the type ECDSA from Project Wycheproof, for signatures.h.

Usage: make_wycheproof.py DIRECTORY

DIRECTORY is a clone of https://github.com/C2SP/wycheproof. The files in the directory wycheproof were made from the commit
cb2308fa39a7451e03405ef4796d62dc9924d82d. Its license is next to them. They are lists of strings in C, because the boards
have no files at the start. Each string is one of these, with the numbers in hexadecimal digits:

  key KEY                             the next lines use this one: 4, X and Y
  valid NUMBER MESSAGE SIGNATURE      the number is the one of Wycheproof, and "-" is an empty text
  invalid NUMBER MESSAGE SIGNATURE
"""

import json
import pathlib
import sys

DATA = pathlib.Path(__file__).resolve().parent
FILES = {"p384.inc": "ecdsa_secp384r1_sha384_test.json",
         "p521.inc": "ecdsa_secp521r1_sha512_test.json"}


def main():
    for name, source in FILES.items():
        content = json.loads(
            (pathlib.Path(sys.argv[1]) / "testvectors_v1" / source).read_text(encoding="utf-8"))
        lines = []
        for group in content["testGroups"]:
            lines.append(f"key {group['publicKey']['uncompressed']}")
            lines += (f"{test['result']} {test['tcId']} {test['msg'] or '-'} {test['sig'] or '-'}"
                      for test in group["tests"])
        text = "".join(f'"{line}",\n' for line in lines)
        (DATA / "wycheproof" / name).write_text(text, encoding="ascii")


if __name__ == "__main__":
    main()

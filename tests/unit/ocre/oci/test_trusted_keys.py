#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Test the script that puts the trusted keys into a firmware.

Usage: test_trusted_keys.py
"""

import pathlib
import subprocess
import sys
import tempfile
import unittest

HERE = pathlib.Path(__file__).resolve().parent
SCRIPT = HERE.parents[3] / "src/ocre/oci/trusted_keys.py"
TRUSTED = (HERE / "data/trusted.pem").read_text(encoding="ascii")
OTHER = (HERE / "data/other.pem").read_text(encoding="ascii")


def content(text):
    """Everything but the ends of the lines"""
    return "".join(text.split())


class TrustedKeys(unittest.TestCase):
    def setUp(self):
        self.directory = pathlib.Path(
            self.enterContext(tempfile.TemporaryDirectory()))

    def convert(self, *texts):
        """Returns what the program gets, or the error"""
        paths = []
        for i, text in enumerate(texts):
            paths.append(self.directory / f"{i}.pem")
            paths[-1].write_text(text, encoding="latin-1", newline="")
        output = self.directory / "keys.inc"
        result = subprocess.run([sys.executable, str(SCRIPT), str(output), *map(str, paths)], capture_output=True,
                                text=True, check=False)
        if result.returncode:
            self.assertFalse(output.exists())
            return result.stderr
        data = bytes(int(value, 16) for value in output.read_text(
            encoding="ascii").replace("\n", "").split(",")[:-1])
        self.assertEqual(0, data[-1])
        return data[:-1].decode("ascii")

    def test_keys(self):
        self.assertEqual("", self.convert())
        self.assertEqual(content(TRUSTED), content(self.convert(TRUSTED)))
        both = content(TRUSTED + OTHER)
        self.assertEqual(both, content(self.convert(TRUSTED, OTHER)))
        self.assertEqual(both, content(self.convert(
            "Ours:\r\n" + TRUSTED.replace("\n", "\r\n") + "\xe9\n" + OTHER)))

    def test_wrong_files(self):
        lines = TRUSTED.splitlines()
        # Another point, which is not on the curve
        changed = "\n".join(
            [lines[0], lines[1], ("A" if lines[2][0] != "A" else "B") + lines[2][1:], lines[3]])
        for text in ("", "text", TRUSTED[:60], TRUSTED.replace("PUBLIC", "RSA PUBLIC"), changed,
                     TRUSTED + changed, TRUSTED + OTHER[:60], "\n".join([lines[0], lines[1], lines[3]]), TRUSTED.replace(lines[1][:4], "????")):
            with self.subTest(text):
                self.assertIn(
                    "0.pem: this is not a public key of the type ECDSA P-256", self.convert(text))
                self.assertIn("1.pem: this is not",
                              self.convert(TRUSTED, text))

    def test_private_key(self):
        for kind in ("PRIVATE KEY", "EC PRIVATE KEY", "ENCRYPTED PRIVATE KEY"):
            private = f"-----BEGIN {kind}-----\nAAAA\n-----END {kind}-----\n"
            self.assertIn("this is a private key",
                          self.convert(TRUSTED + private))


if __name__ == "__main__":
    unittest.main()

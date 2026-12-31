#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Test the script that puts the trusted keys into a firmware.

Usage: test_trusted_keys.py
"""

import base64
import pathlib
import subprocess
import sys
import tempfile
import unittest

HERE = pathlib.Path(__file__).resolve().parent
SCRIPT = HERE.parents[3] / "src/ocre/oci/trusted_keys.py"
TRUSTED = (HERE / "data/trusted.pem").read_text(encoding="ascii")
OTHER = (HERE / "data/other.pem").read_text(encoding="ascii")
SMALL = (HERE / "data/small.pem").read_text(encoding="ascii")


def content(text):
    """Everything but the ends of the lines"""
    return "".join(text.split())


class TrustedKeys(unittest.TestCase):
    def setUp(self):
        self.directory = pathlib.Path(
            self.enterContext(tempfile.TemporaryDirectory()))

    def convert(self, *texts, types="P-384 P-521"):
        """Returns what the program gets, or the error"""
        paths = []
        for i, text in enumerate(texts):
            paths.append(self.directory / f"{i}.pem")
            paths[-1].write_text(text, encoding="latin-1", newline="")
        output = self.directory / "keys.inc"
        output.unlink(missing_ok=True)
        result = subprocess.run([sys.executable, str(SCRIPT), str(output), types, *map(str, paths)], capture_output=True,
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
        other_lines = OTHER.splitlines()

        def change(old):
            # Another point, which is not on the curve
            new = list(old)
            new[2] = ("A" if old[2][0] != "A" else "B") + old[2][1:]
            return "\n".join(new)

        for text in ("", "text", TRUSTED[:60], TRUSTED.replace("PUBLIC", "RSA PUBLIC"), change(lines),
                     change(other_lines), TRUSTED +
                     change(lines), TRUSTED + OTHER[:60],
                     "\n".join(lines[:2] + lines[3:]), TRUSTED.replace(lines[1][:4], "????")):
            with self.subTest(text):
                self.assertIn(
                    "0.pem: this is not a public key of the type ECDSA P-384 or P-521 in the PEM format",
                    self.convert(text))
                self.assertIn("1.pem: this is not",
                              self.convert(TRUSTED, text))

    def test_large_numbers(self):
        # With the prime number of the curve added to one of them, it would be the same point
        start = "-----BEGIN PUBLIC KEY-----"
        end = "-----END PUBLIC KEY-----"
        data = base64.b64decode(
            content(OTHER)[len(content(start)):-len(content(end))])
        for position in (-132, -66):
            stop = len(data) + position + 66
            number = int.from_bytes(data[position:stop], "big") + 2**521 - 1
            changed = b"".join(
                (data[:position], number.to_bytes(66, "big"), data[stop:]))
            with self.subTest(position):
                self.assertIn("0.pem: this is not a public key of the type ECDSA",
                              self.convert(f"{start}\n{base64.b64encode(changed).decode()}\n{end}\n"))

    def test_types(self):
        self.assertEqual("", self.convert(types=""))
        self.assertIn("0.pem: this firmware cannot check signatures",
                      self.convert(TRUSTED, types=""))
        self.assertIn("0.pem: this is a key of the type ECDSA P-256, which this firmware does not accept. "
                      "Use one of the type P-384 or P-521. To create one: openssl genpkey -algorithm EC "
                      "-pkeyopt ec_paramgen_curve:P-384 -pkeyopt ec_param_enc:named_curve "
                      "-aes256 -out release.key",
                      self.convert(SMALL))
        for key, other, name, other_name in ((TRUSTED, OTHER, "P-384", "P-521"), (OTHER, TRUSTED, "P-521", "P-384")):
            self.assertEqual(content(key), content(
                self.convert(key, types=name)))
            option = "CONFIG_OCRE_SIGNATURE_" + other_name.replace("-", "")
            self.assertIn(f"1.pem: this is a key of the type ECDSA {other_name}, which this firmware does not "
                          f"accept. Use one of the type {name}, or enable {
                              option}. To create one: openssl "
                          f"genpkey -algorithm EC -pkeyopt ec_paramgen_curve:{
                              name} ",
                          self.convert(key, other, types=name))
            self.assertIn(f"this is not a public key of the type ECDSA {name} in",
                          self.convert("text", types=name))

    def test_private_key(self):
        for kind in ("PRIVATE KEY", "EC PRIVATE KEY", "ENCRYPTED PRIVATE KEY"):
            private = f"-----BEGIN {kind}-----\nAAAA\n-----END {kind}-----\n"
            self.assertIn("this is a private key",
                          self.convert(TRUSTED + private))


if __name__ == "__main__":
    unittest.main()

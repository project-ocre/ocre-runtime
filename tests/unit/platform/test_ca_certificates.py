#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Test the script that puts the trusted certificates in a firmware.

Usage: test_ca_certificates.py
"""

import pathlib
import ssl
import subprocess
import sys
import tempfile
import unittest

SCRIPT = pathlib.Path(__file__).resolve(
).parents[3] / "src/platform/common/ca_certificates.py"

# Made with: openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:P-256
# -nodes -days 36500 -subj "/CN=Ocre test"
CERTIFICATE = """-----BEGIN CERTIFICATE-----
MIIBXTCCAQSgAwIBAgIUM7ZpkTgZHLcE+CRgaI5/Xc3kse4wCgYIKoZIzj0EAwIw
FDESMBAGA1UEAwwJT2NyZSB0ZXN0MCAXDTI2MTIyNjEzMzk0M1oYDzIxMjYxMjAy
MTMzOTQzWjAUMRIwEAYDVQQDDAlPY3JlIHRlc3QwWTATBgcqhkjOPQIBBggqhkjO
PQMBBwNCAAS0+I9z3vtHSR1OzfEec+aY+xJuebYdLGiN/OWf9q64WMVmLEZzgfnV
9LpHlbVJnsD8APdTqvPddzVr5XFKbSbOozIwMDAdBgNVHQ4EFgQU8YtsLQbAR3LK
hWr2SAMVdHQfSGMwDwYDVR0TAQH/BAUwAwEB/zAKBggqhkjOPQQDAgNHADBEAiAO
FRh0AkxrgOlImrWJL5npJ9hG6GSqT3GaW2V2AQ0p0wIgJlgpltdRSOYFDLoyFvDK
gIG0L3ieD/qsgDcAveErwrs=
-----END CERTIFICATE-----
"""


class CaCertificates(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.output = pathlib.Path(self.directory.name) / "output.inc"

    def convert(self, *contents):
        """Run the script with these files. Returns its result."""
        paths = []
        for number, content in enumerate(contents):
            path = pathlib.Path(self.directory.name) / f"input{number}"
            path.write_bytes(content)
            paths.append(path)
        return subprocess.run([sys.executable, SCRIPT, self.output, *paths],
                              capture_output=True, text=True, check=False)

    def text(self):
        """The string that the firmware gets"""
        data = bytes(int(line.rstrip(","), 16)
                     for line in self.output.read_text().splitlines())
        self.assertEqual(data[-1], 0)
        return data[:-1].decode()

    def test_formats(self):
        der = ssl.PEM_cert_to_DER_cert(CERTIFICATE)
        result = self.convert(CERTIFICATE.encode(), der,
                              b"-----BEGIN PRIVATE KEY-----\nAAAA\n"
                              b"-----END PRIVATE KEY-----\n" + CERTIFICATE.encode() * 2)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.text().count("-----BEGIN CERTIFICATE-----"), 4)
        self.assertNotIn("PRIVATE", self.text())

    def test_no_files(self):
        self.assertEqual(self.convert().returncode, 0)
        self.assertEqual(self.text(), "")

    def test_not_a_certificate(self):
        result = self.convert(b"something else")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("not a certificate", result.stderr)

    def test_damaged(self):
        lines = CERTIFICATE.splitlines()
        cases = {
            "a line is missing": lines[:4] + lines[5:],
            "wrong characters": lines[:3] + ["!!" + lines[3][2:]] + lines[4:],
            "the end is missing": lines[:5] + lines[-1:],
            "the file was cut off": lines[:5],
        }
        for name, damaged in cases.items():
            with self.subTest(name):
                result = self.convert(
                    CERTIFICATE.encode(), ("\n".join(damaged) + "\n").encode())
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("input1: a certificate is damaged",
                              result.stderr)
                self.assertNotIn("Traceback", result.stderr)

        # Also in the other format
        der = ssl.PEM_cert_to_DER_cert(CERTIFICATE)
        result = self.convert(der[:100] + bytes(len(der) - 100))
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("a certificate is damaged", result.stderr)


if __name__ == "__main__":
    unittest.main()

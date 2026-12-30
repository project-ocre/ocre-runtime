#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Write the certificates that are trusted as the content of an array in C.

Usage: ca_certificates.py OUTPUT [FILE...]

Each file has one certificate in the DER format, or any number of them in the
PEM format. The result is a string in the PEM format, which is empty if there
are no files. Everything else in the files is ignored, such as private keys.
"""

import pathlib
import re
import ssl
import sys

PEM = re.compile(
    "-----BEGIN CERTIFICATE-----.*?-----END CERTIFICATE-----\n?", re.DOTALL)


def read_certificates(path):
    data = pathlib.Path(path).read_bytes()
    try:
        if b"-----BEGIN " in data:
            texts = PEM.findall(data.decode("latin-1").replace("\r", ""))
            found = [ssl.PEM_cert_to_DER_cert(text) for text in texts]
            if len(texts) != data.count(b"-----BEGIN CERTIFICATE-----"):
                raise ValueError("it has no end")
        else:
            # A sequence, with a length of two bytes
            found = [data] if data[:2] == b"\x30\x82" and len(
                data) == int.from_bytes(data[2:4], "big") + 4 else []

        # The conversion accepts a certificate with a part missing. The device
        # would only find it at the first download, so parse each one now.
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
        for certificate in found:
            context.load_verify_locations(cadata=certificate)
    except (ssl.SSLError, ValueError) as error:
        sys.exit(f"{path}: a certificate is damaged: {error}")
    if not found:
        sys.exit(f"{path}: this is not a certificate in the PEM or DER format")
    return found


def main():
    text = "".join(ssl.DER_cert_to_PEM_cert(certificate)
                   for path in sys.argv[2:] for certificate in read_certificates(path))
    data = text.encode() + b"\0"
    pathlib.Path(sys.argv[1]).write_text(
        "".join(f"0x{byte:02x},\n" for byte in data))


if __name__ == "__main__":
    main()

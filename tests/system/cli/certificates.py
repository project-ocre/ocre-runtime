# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Certificates that are only for one test. They are never in the repository, because everybody would have the keys."""

import os
import shutil
import ssl
import subprocess
import tempfile

# The kinds of keys that most servers use
KEYS = {
    "ec": ["-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256"],
    "rsa": ["-newkey", "rsa:2048"],
}

CONFIGURATION = """
[req]
distinguished_name = name
[name]
[authority]
basicConstraints = critical, CA:TRUE
[ca]
default_ca = test
[test]
database = index.txt
new_certs_dir = .
rand_serial = yes
unique_subject = no
default_md = sha256
policy = policy
[policy]
commonName = supplied
"""


def openssl(directory, *args):
    result = subprocess.run(["openssl", *args], cwd=directory, stdin=subprocess.DEVNULL,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if result.returncode:
        raise RuntimeError(f"openssl {' '.join(args)}: {result.stdout}")


def create_authority(directory, key):
    """Create ca.pem, and ca.der with the same certificate. The key and what openssl needs are also there."""
    os.makedirs(directory, exist_ok=True)
    with open(os.path.join(directory, "openssl.cnf"), "w", encoding="utf-8") as f:
        f.write(CONFIGURATION)
    with open(os.path.join(directory, "index.txt"), "w", encoding="utf-8"):
        pass
    openssl(directory, "req", "-x509", "-config", "openssl.cnf", "-extensions", "authority", *KEYS[key], "-nodes",
            "-keyout", "ca.key", "-out", "ca.pem", "-days", "3650", "-subj", f"/CN=Test authority {key}")
    openssl(directory, "x509", "-in", "ca.pem",
            "-outform", "DER", "-out", "ca.der")


def create_authorities(directory):
    """Create the authorities that the target trusts, one for each kind of key"""
    for key in KEYS:
        create_authority(os.path.join(directory, key), key)


def create_server(authority, key, names, start="20250101000000Z", end="20991231235959Z"):
    """Create a certificate for a server. Returns what a web server in Python needs to use it.

    The names are as in "DNS:localhost,IP:127.0.0.1"."""
    # Several tests can use the same authority at the same time
    with tempfile.TemporaryDirectory(prefix="ocre-cli-server-") as directory:
        shutil.copytree(authority, directory, dirs_exist_ok=True)
        with open(os.path.join(directory, "names.txt"), "w", encoding="utf-8") as f:
            f.write(f"subjectAltName = {names}\n")
        openssl(directory, "req", "-config", "openssl.cnf", *KEYS[key], "-nodes",
                "-keyout", "server.key", "-out", "server.csr", "-subj", "/CN=Test server")
        openssl(directory, "ca", "-batch", "-config", "openssl.cnf", "-cert", "ca.pem", "-keyfile", "ca.key", "-notext",
                "-in", "server.csr", "-out", "server.pem", "-extfile", "names.txt", "-startdate", start,
                "-enddate", end)
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(os.path.join(
            directory, "server.pem"), os.path.join(directory, "server.key"))
    return context

#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Sign the image of ocre-image.tar.gz again, for the tests of signatures.

Usage: make_signatures.py OCRE_IMAGE

Needs openssl, cosign 3, and crane and oras for a registry. The keys are new each time, and only the public ones stay:

  trusted.pem         the key of signed.tar.gz and of most lines in signatures.txt
  other.pem           the key of cosign.tar.gz
  signatures.txt      a name, and a bundle that is right or has one mistake, in each line
"""

import base64
import gzip
import json
import os
import pathlib
import subprocess
import sys
import tempfile
import time

DATA = pathlib.Path(__file__).resolve().parent
TYPE = "application/vnd.in-toto+json"
REGISTRY = "127.0.0.1:5124"


def run(*command, **options):
    return subprocess.run(command, check=True, stdout=subprocess.PIPE, **options).stdout


def make_key(name):
    run("openssl", "genpkey", "-algorithm", "EC", "-pkeyopt",
        "ec_paramgen_curve:P-256", "-out", f"{name}.key")
    run("openssl", "pkey", "-in", f"{name}.key",
        "-pubout", "-out", str(DATA / f"{name}.pem"))


def sign(statement, key="trusted", kind=TYPE, signed_kind=None):
    data = statement if isinstance(
        statement, bytes) else json.dumps(statement).encode()
    kind_there = signed_kind or kind
    signed = f"DSSEv1 {len(kind_there)} {kind_there} {len(data)} ".encode() + \
        data
    signature = run("openssl", "dgst", "-sha256",
                    "-sign", f"{key}.key", input=signed)
    return {"dsseEnvelope": {"payload": base64.b64encode(data).decode(), "payloadType": kind,
                             "signatures": [{"sig": base64.b64encode(signature).decode()}]}}


def make_bundles(digest):
    statement = {"_type": "https://in-toto.io/Statement/v1", "subject": [{"digest": {"sha256": digest}}],
                 "predicateType": "https://sigstore.dev/cosign/sign/v1", "predicate": {}}
    right, other = sign(statement), sign(statement, "other")
    envelope, other_envelope = right["dsseEnvelope"], other["dsseEnvelope"]
    subject = statement["subject"][0]

    def change(**changes):
        return {"dsseEnvelope": {**envelope, **changes}}

    return {
        "right": right,
        "several subjects": sign({**statement, "subject": [{"digest": {"sha256": "0" * 64}}, {}, 5, subject]}),
        "several signatures": change(signatures=[{}, 5, *other_envelope["signatures"], *envelope["signatures"]]),
        "other key": other,
        "other signature": change(signatures=other_envelope["signatures"]),
        "other type in the signature": sign(statement, signed_kind="application/json"),
        "no signature": change(signatures=[]),
        "too many signatures": change(signatures=[{}] * 8 + envelope["signatures"]),
        "other image": sign({**statement, "subject": [{"digest": {"sha256": "0" * 64}}]}),
        "other hash": sign({**statement, "subject": [{"digest": {"sha512": digest}}]}),
        "no subject": sign({**statement, "subject": []}),
        # The same key can say other things about an image
        "attestation": sign({**statement, "predicateType": "https://slsa.dev/provenance/v1"}),
        "other statement": sign({**statement, "_type": "https://in-toto.io/Statement/v0.1"}),
        "other payload": sign(statement, kind="application/json"),
        "no JSON": sign(b"sha256:" + digest.encode()),
        "no base64": change(payload="?" + envelope["payload"][1:]),
        "no envelope": {"messageSignature": {"signature": envelope["signatures"][0]["sig"]}},
    }


def make_cosign(directory):
    """cosign can only sign an image in a registry"""
    environment = {**os.environ, "COSIGN_PASSWORD": "", "HOME": directory}
    options = ["--allow-http-registry", "--yes",
               "--use-signing-config=false", "--tlog-upload=false"]
    registry = subprocess.Popen(["crane", "registry", "serve", "--address", REGISTRY],
                                env={**environment, "PORT": REGISTRY.partition(":")[2]})
    try:
        time.sleep(2)
        name = f"{REGISTRY}/user/hello"
        output = run(
            sys.executable, sys.argv[1], "push", "image.tar", f"{name}:1.0", text=True)
        digest = output.strip().partition("@")[2]
        run("cosign", "import-key-pair", "--key", "other.key",
            "--output-key-prefix", "cosign", env=environment)
        run("cosign", "sign", "--key", "cosign.key", *
            options, f"{name}@{digest}", env=environment)
        run("oras", "copy", "-r", "--from-plain-http", "--to-oci-layout",
            f"{name}:1.0", "layout:1.0", env=environment)
        run("tar", "--sort=name", "-cf", "cosign.tar", "-C",
            "layout", "index.json", "oci-layout", "blobs")
    finally:
        registry.terminate()
        registry.wait()


def main():
    sys.argv[1] = os.path.abspath(sys.argv[1])
    with tempfile.TemporaryDirectory() as directory:
        os.chdir(directory)
        make_key("trusted")
        make_key("other")
        pathlib.Path("image.tar").write_bytes(
            gzip.decompress((DATA / "ocre-image.tar.gz").read_bytes()))
        # In the same way as in make_images.sh
        pathlib.Path("hello.wasm").write_bytes(b"\0asm\1\0\0\0")
        digest = run(sys.executable, sys.argv[1], "build", "-t", "ghcr.io/user/hello:1.0", "-o", "signed.tar",
                     "--env", "MODE=auto", "--need", "server:/dev/server=connection,about=Where to\\, or address",
                     "--need", "led:/dev/led=pin,out,optional", "--sign-key", "trusted.key", "hello.wasm", "--port",
                     "80", text=True).strip().partition(":")[2]
        make_cosign(directory)
        for name in ("signed.tar", "cosign.tar"):
            (DATA / f"{name}.gz").write_bytes(gzip.compress(
                pathlib.Path(name).read_bytes(), 9, mtime=0))
        (DATA / "signatures.txt").write_text("".join(
            f"{name}\t{json.dumps(bundle)}\n" for name, bundle in make_bundles(digest).items()))


if __name__ == "__main__":
    main()

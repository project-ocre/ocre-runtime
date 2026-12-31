#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Sign the image of ocre-image.tar.gz again, for the tests of signatures.

Usage: make_signatures.py OCRE_IMAGE

Needs openssl, cosign 3, oras, and zot for a registry. The keys are new each time, and only the public ones stay:

  trusted.pem         the key of signed.tar.gz and of most lines in signatures.txt, P-384
  other.pem           the key of cosign.tar.gz, P-521
  small.pem           a key of the type P-256, which is not accepted
  signatures.txt      a name, and a bundle that is right or has one mistake, in each line
"""

import gzip
import importlib.machinery
import importlib.util
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import time

DATA = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(DATA.parents[3] / "system/cli"))

import signatures  # noqa: E402 pylint: disable=wrong-import-position

REGISTRY = "127.0.0.1:5124"


def run(*command, **options):
    return subprocess.run(command, check=True, stdout=subprocess.PIPE, **options).stdout


def make_key(name, curve):
    signatures.create_key(f"{name}.key", curve)
    shutil.copy(f"{name}.pem", DATA / f"{name}.pem")


def make_bundles(digest):
    def sign(statement, key="trusted", **mistakes):
        return signatures.make_bundle(statement, f"{key}.key", **mistakes)

    statement = signatures.make_statement(digest)
    right, other, small = (sign(statement, name)
                           for name in ("trusted", "other", "small"))
    envelope = right["dsseEnvelope"]
    first, second = (bundle["dsseEnvelope"]["signatures"]
                     for bundle in (right, other))
    subject = statement["subject"][0]

    def change(**changes):
        return {"dsseEnvelope": {**envelope, **changes}}

    return {
        "right": right,
        "several subjects": sign({**statement, "subject": [{"digest": {"sha256": "0" * 64}}, {}, 5, subject]}),
        "several signatures": change(signatures=first + second),
        "other key": other,
        "small key": small,
        "other signature": change(signatures=second),
        "other type in the signature": sign(statement, signed_kind="application/json"),
        "hash of a small key": sign(statement, signed_hash="sha256"),
        "hash of a large key": sign(statement, signed_hash="sha512"),
        "no signature": change(signatures=[]),
        "other things and a signature": change(signatures=[{}, 5, *first]),
        "other image": sign({**statement, "subject": [{"digest": {"sha256": "0" * 64}}]}),
        "other hash": sign({**statement, "subject": [{"digest": {"sha512": digest}}]}),
        "no subject": sign({**statement, "subject": []}),
        # The same key can say other things about an image
        "attestation": sign({**statement, "predicateType": "https://slsa.dev/provenance/v1"}),
        "other statement": sign({**statement, "_type": "https://in-toto.io/Statement/v0.1"}),
        "other payload": sign(statement, kind="application/json"),
        "no JSON": sign(b"sha256:" + digest.encode()),
        "no base64": change(payload="?" + envelope["payload"][1:]),
        "no envelope": {"messageSignature": {"signature": first[0]["sig"]}},
    }


def make_signed():
    """Add a signature to the image. The rest is as ocre-image has made it."""
    loader = importlib.machinery.SourceFileLoader("ocre_image", sys.argv[1])
    ocre_image = importlib.util.module_from_spec(
        importlib.util.spec_from_loader("ocre_image", loader))
    loader.exec_module(ocre_image)
    layout = ocre_image.Layout.read("image.tar")
    signatures.add_signature(layout, layout.images[0], "trusted.key")
    pathlib.Path("signed.tar").write_bytes(layout.to_bytes())
    return layout.images[0]["digest"].partition(":")[2]


def make_cosign(directory):
    """cosign can only sign an image in a registry"""
    environment = {**os.environ, "COSIGN_PASSWORD": "", "HOME": directory}
    options = ["--allow-http-registry", "--yes",
               "--use-signing-config=false", "--tlog-upload=false"]
    address, port = REGISTRY.split(":")
    pathlib.Path("zot.json").write_text(json.dumps({
        "distSpecVersion": "1.1.1", "storage": {"rootDirectory": f"{directory}/zot"},
        "http": {"address": address, "port": port}, "log": {"level": "error"}}), encoding="utf-8")
    with subprocess.Popen(["zot", "serve", "zot.json"], env=environment) as registry:
        try:
            time.sleep(5)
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


def main():
    sys.argv[1] = os.path.abspath(sys.argv[1])
    with tempfile.TemporaryDirectory() as directory:
        os.chdir(directory)
        make_key("trusted", "P-384")
        make_key("other", "P-521")
        make_key("small", "P-256")
        pathlib.Path("image.tar").write_bytes(
            gzip.decompress((DATA / "ocre-image.tar.gz").read_bytes()))
        digest = make_signed()
        make_cosign(directory)
        for name in ("signed.tar", "cosign.tar"):
            (DATA / f"{name}.gz").write_bytes(gzip.compress(
                pathlib.Path(name).read_bytes(), 9, mtime=0))
        (DATA / "signatures.txt").write_text("".join(
            f"{name}\t{json.dumps(bundle)}\n" for name, bundle in make_bundles(digest).items()))


if __name__ == "__main__":
    main()

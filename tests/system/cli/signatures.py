# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Keys and signatures of images, in the format of cosign 3.

ocre-image can also sign. But the tests also need what it refuses, such as signatures with a key that is too small.
"""

import base64
import json
import pathlib
import subprocess

PAYLOAD = "application/vnd.in-toto+json"
BUNDLE = "application/vnd.dev.sigstore.bundle.v0.3+json"
MANIFEST = "application/vnd.oci.image.manifest.v1+json"
EMPTY = "application/vnd.oci.empty.v1+json"

# Each type of key has its own hash. The size of the public key tells the type.
HASHES = {91: "sha256", 120: "sha384", 158: "sha512"}


def openssl(*arguments, data=b""):
    return subprocess.run(["openssl", *map(str, arguments)], input=data, stdout=subprocess.PIPE, check=True).stdout


def create_key(path, curve="P-384"):
    """Create a private key. The public one is next to it, with the ending .pem"""
    path = pathlib.Path(path)
    openssl("genpkey", "-algorithm", "EC", "-pkeyopt",
            f"ec_paramgen_curve:{curve}", "-pkeyopt", "ec_param_enc:named_curve", "-out", path)
    openssl("pkey", "-in", path, "-pubout", "-out", path.with_suffix(".pem"))


def make_statement(digest):
    """What the owner of a key signs. The digest is without "sha256:"."""
    return {"_type": "https://in-toto.io/Statement/v1", "subject": [{"digest": {"sha256": digest}}],
            "predicateType": "https://sigstore.dev/cosign/sign/v1", "predicate": {}}


def make_bundle(statement, key, kind=PAYLOAD, signed_kind=None, signed_hash=None):
    """A document with a signature. The last arguments are for mistakes: another type or hash than the right one."""
    data = statement if isinstance(
        statement, bytes) else json.dumps(statement).encode()
    signed_kind = signed_kind or kind
    text = f"DSSEv1 {len(signed_kind)} {signed_kind} {len(data)} ".encode() + \
        data
    public = openssl("pkey", "-in", key, "-pubout", "-outform", "DER")
    signature = openssl(
        "dgst", f"-{signed_hash or HASHES[len(public)]}", "-sign", key, data=text)
    return {"dsseEnvelope": {"payload": base64.b64encode(data).decode(), "payloadType": kind,
                             "signatures": [{"sig": base64.b64encode(signature).decode()}]}}


def add_signature(layout, image, key):
    """Sign an image in a Layout of ocre-image. The signature is a small image of its own."""
    bundle = make_bundle(make_statement(
        image["digest"].partition(":")[2]), key)
    bundle["mediaType"] = BUNDLE
    manifest = {"schemaVersion": 2, "mediaType": MANIFEST, "artifactType": BUNDLE,
                "config": layout.add(EMPTY, b"{}"),
                "layers": [layout.add(BUNDLE, json.dumps(bundle).encode())],
                "subject": {name: image[name] for name in ("mediaType", "digest", "size")}}
    layout.referrers.append(
        {**layout.add(MANIFEST, json.dumps(manifest).encode()), "artifactType": BUNDLE})

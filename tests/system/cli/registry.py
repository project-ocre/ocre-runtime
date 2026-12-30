# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""A registry for test_cli.py, which can also do what goes wrong with the real ones.

It has the part of the OCI Distribution Specification that is necessary to download images.
"""

import base64
import hashlib
import http.server
import io
import json
import re
import tarfile
import threading

DIGEST = re.compile(r"/v2/(.+)/(manifests|blobs)/(sha256:[0-9a-f]{64})$")
TAG = re.compile(r"/v2/(.+)/manifests/([^/]+)$")
REFERRERS = re.compile(r"/v2/(.+)/referrers/(sha256:[0-9a-f]{64})$")


class Registry:
    def __init__(self, host, context=None):
        """The host is the address where the target finds this computer. With a context from the ssl module, it only
        accepts https."""
        class Handler(http.server.BaseHTTPRequestHandler):
            registry = self

            def do_GET(self):
                self.registry.answer(self)

            def log_message(self, *args):
                pass

        self.blobs = {}
        #: The digest for each name with its tag
        self.tags = {}
        #: What belongs to an image, such as its signatures: a list for each digest
        self.referrers = {}
        #: An old registry does not know them. Then the list has the digest of the image as its tag.
        self.has_referrers = True
        #: Parts of files, to continue after a lost connection
        self.has_ranges = True
        #: With this, it still answers the question for them, with an empty list
        self.answers_referrers = False
        #: How many of them are in one answer, which then has the address of the next one. None for all of them.
        self.page_size = None
        #: The user and the password. None if everything is public.
        self.login = None
        #: What was asked for, in this order: a name with a tag, or a digest, or "token"
        self.requests = []
        #: The headers Authorization that came with the requests
        self.authorizations = []
        #: The status of all the answers, and more headers, or None for the right ones
        self.status = None
        self.headers = {}
        #: Another registry which has the files. This one only knows where they are.
        self.storage = None
        #: The next answers with a file with more than this number of bytes end after them
        self.lost_after = None
        self.lost_count = 0
        #: Called once, before the next file is sent. Until it returns, the client waits.
        self.before_content = None
        #: Files with another content than the one of their digest
        self.damaged = set()
        self.token = "token-of-the-test"
        #: The server that gives the tokens, or None for this one
        self.realm = None
        self.server = http.server.ThreadingHTTPServer(("0.0.0.0", 0), Handler)
        self.host = f"{host}:{self.server.server_address[1]}"
        self.scheme = "https" if context else "http"
        if context:
            self.server.socket = context.wrap_socket(
                self.server.socket, server_side=True)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def add(self, name, data):
        """Add the image of a file. The name has a tag. Returns its digest."""
        with tarfile.open(fileobj=io.BytesIO(data)) as archive:
            for member in archive:
                if member.name.startswith("blobs/sha256/"):
                    self.blobs["sha256:" + member.name.rpartition(
                        "/")[2]] = archive.extractfile(member).read()
            manifest, * \
                others = json.load(archive.extractfile("index.json"))[
                    "manifests"]
        self.tags[name] = manifest["digest"]
        self.referrers.setdefault(manifest["digest"], []).extend(others)
        return manifest["digest"]

    def is_allowed(self, request):
        authorization = request.headers["Authorization"]
        if authorization:
            self.authorizations.append(authorization)
        return self.login is None or authorization == f"Bearer {self.token}"

    def give_token(self, request):
        """The token is only for who has the password"""
        user, password = self.login or ("", "")
        expected = "Basic " + \
            base64.b64encode(f"{user}:{password}".encode()).decode()
        self.requests.append("token")
        if self.login and request.headers["Authorization"] != expected:
            self.send(request, 401, b"{}")
        else:
            self.send(request, 200, json.dumps({"token": self.token}).encode())

    @staticmethod
    def send(request, status, data, headers=None, length=None):
        request.send_response(status)
        for name, value in (headers or {}).items():
            request.send_header(name, value)
        request.send_header("Content-Length", str(len(data)
                            if length is None else length))
        request.end_headers()
        request.wfile.write(data)

    def answer(self, request):
        path = request.path.split("?")[0]
        if path == "/token":
            self.give_token(request)
        elif not self.is_allowed(request):
            self.send(request, 401, b"{}", {
                "WWW-Authenticate": f'Bearer realm="{self.realm or f"{self.scheme}://{self.host}"}/token",service="test"'})
        elif path == "/v2/":
            self.send(request, 200, b"{}")
        elif self.status:
            self.send(request, self.status, b"{}", self.headers)
        elif (match := REFERRERS.match(path)) and (self.has_referrers or self.answers_referrers):
            self.requests.append("referrers")
            self.send_referrers(
                request, match[2] if self.has_referrers else None)
        elif (match := TAG.match(path)) and match[2].startswith("sha256-") and not self.has_referrers:
            self.requests.append("tag of referrers")
            self.send_referrers(request, match[2].replace("-", ":"))
        else:
            self.send_file(request, path)

    def send_referrers(self, request, digest):
        entries = self.referrers.get(digest, [])
        headers = {}
        if self.page_size:
            # The number of the first one is in the address
            path, _, start = request.path.partition("?from=")
            end = int(start or 0) + self.page_size
            if end < len(entries):
                headers["Link"] = f'<{path}?from={end}>; rel="next"'
            entries = entries[int(start or 0):end]
        index = {"schemaVersion": 2, "mediaType": "application/vnd.oci.image.index.v1+json",
                 "manifests": entries}
        self.send(request, 200, json.dumps(index).encode(), headers)

    def send_file(self, request, path):
        match = DIGEST.match(path)
        digest = match and match[3]
        if match:
            self.requests.append(digest)
        elif match := TAG.match(path):
            self.requests.append(f"{match[1]}:{match[2]}")
            digest = self.tags.get(f"{match[1]}:{match[2]}")
        data = self.blobs.get(digest)
        if data is None:
            self.send(request, 404, b"{}")
        elif self.storage and "/blobs/" in path:
            address = f"{self.storage.scheme}://{self.storage.host}{path}"
            self.send(request, 307, b"", {"Location": address})
        else:
            self.send_content(request, data, digest)

    def send_content(self, request, data, digest):
        function, self.before_content = self.before_content, None
        if function:
            function()
        start = 0
        part = self.has_ranges and re.match(
            r"bytes=(\d+)-$", request.headers["Range"] or "")
        if part:
            start = int(part[1])
        if digest in self.damaged:
            data = data[:-1] + bytes([data[-1] ^ 1])
        assert digest in self.damaged or hashlib.sha256(
            data).hexdigest() == digest.partition(":")[2]
        data = data[start:]
        length = len(data)
        if self.lost_count and length > self.lost_after:
            self.lost_count -= 1
            data = data[:self.lost_after]
        self.send(request, 206 if part else 200, data, self.headers, length)

    def stop(self):
        self.server.shutdown()
        self.server.server_close()

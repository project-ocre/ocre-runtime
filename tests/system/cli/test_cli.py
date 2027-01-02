#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Test the ocre command line, in the same way for all the programs that have it.

The test types commands in a terminal, and checks what appears there. The
images come from a web server of the test. Check docs/contributing/tests/EndToEndTests.md.
"""

import argparse
import base64
import collections
import contextlib
import faulthandler
import functools
import hashlib
import http.server
import importlib.machinery
import importlib.util
import io
import json
import os
import pathlib
import re
import secrets
import select as select_module
import signal
import socket
import socketserver
import ssl
import struct
import subprocess
import sys
import tarfile
import tempfile
import threading
import time
import unittest

import certificates
import signatures
import skips
import targets
from documented import Drivers, Page
from registry import Registry
from terminal import Ended, Terminal

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path += [str(ROOT / "tests/system/docs"),
             str(ROOT / "docs"), str(ROOT / "tests")]

import examples  # noqa: E402 pylint: disable=wrong-import-position
import parallel  # noqa: E402 pylint: disable=wrong-import-position
from guards import select  # noqa: E402 pylint: disable=wrong-import-position

APPS = ROOT / "tests/system/apps"

# The script of the users, which has no ending
sys.dont_write_bytecode = True
_loader = importlib.machinery.SourceFileLoader(
    "ocre_image", str(ROOT / "ocre-sdk/tools/ocre-image"))
ocre_image = importlib.util.module_from_spec(
    importlib.util.spec_from_loader("ocre_image", _loader))
_loader.exec_module(ocre_image)

CTRL_C = "\x03"
CTRL_X = "\x18"

target = None

# Who downloads images uses this
server = None

# The terminals. A board can have only one.
first = None
second = None


def read_app(name):
    """Get a program from its C header"""
    text = (APPS / f"{name}_wasm.h").read_text()
    return bytes(int(byte, 16) for byte in re.findall(r"\b0x([0-9a-f]{2})\b", text))


HEADER = b"\0asm\1\0\0\0"

# What the web server also has, but cannot run
INVALID_IMAGES = {
    "empty": b"",
    "text": b"This is not WebAssembly",
    "header": HEADER[:6],
    "version": b"\0asm\2\0\0\0",
    # A section that should have 100 bytes
    "truncated": HEADER + b"\1\x64\1",
    # A valid program, but there is no function to start
    "nothing": HEADER,
    # It imports the function "env" "missing", and exports it as "_start"
    "import": HEADER + b"\1\4\1\x60\0\0" + b"\2\x0f\1\3env\7missing\0\0" + b"\7\x0a\1\6_start\0\0",
    # It needs 65536 pages, which are 4 GB. There is a function "_start" that does nothing.
    "large": HEADER + b"\1\4\1\x60\0\0" + b"\3\2\1\0" + b"\5\5\1\0\x80\x80\4"
             + b"\7\x13\2\6memory\2\0\6_start\0\0" + b"\x0a\4\1\2\0\x0b",
}

# An image for ocre:api, which does not exist anymore:
# (module (import "env" "ocre_sleep" (func)) (memory (export "memory") 1) (func (export "_start") (call 0)))
OCRE_API = (HEADER + b"\1\4\1\x60\0\0" + b"\2\x12\1\3env\x0aocre_sleep\0\0" + b"\3\2\1\0" + b"\5\3\1\0\1"
            + b"\7\x13\2\6memory\2\0\6_start\0\1" + b"\x0a\6\1\4\0\x10\0\x0b")

# (module (memory (export "memory") 1) (func (export "_start") (loop br 0)))
LOOP = (HEADER + b"\1\4\1\x60\0\0" + b"\3\2\1\0" + b"\5\3\1\0\1"
        + b"\7\x13\2\6memory\2\0\6_start\0\0" + b"\x0a\x09\1\7\0\3\x40\x0c\0\x0b\x0b")

# This is valid, but it can never start, because the data is far after the end of the memory:
# (module (memory (export "memory") 1) (func (export "_start")) (data (i32.const 0x40000000) "x"))
OUTSIDE = (HEADER + b"\1\4\1\x60\0\0" + b"\3\2\1\0" + b"\5\3\1\0\1"
           + b"\7\x13\2\6memory\2\0\6_start\0\0" + b"\x0a\4\1\2\0\x0b"
           + b"\x0b\x0b\1\0\x41\x80\x80\x80\x80\4\x0b\1x")


# A proxy gets the complete URL, and not only the path
URL_FOR_PROXY = "http://ocre.invalid/cli.tar"

# The password is "p@ss:/"
PROXY_LOGIN = "user:p%40ss%3a%2F"
PROXY_LOGIN_SENT = "Basic " + base64.b64encode(b"user:p@ss:/").decode()


class ImageServer:
    #: The ports of all the servers of the test
    ports = set()

    def __init__(self, images, context=None):
        """With a context from the ssl module, it only accepts https"""
        class Handler(http.server.BaseHTTPRequestHandler):
            def is_allowed(self):
                """As a proxy with a password"""
                login = self.headers["Proxy-Authorization"]
                self.owner.login = login
                if self.owner.expected_login in (None, login):
                    return True
                self.send_response(407)
                self.send_header("Proxy-Authenticate", 'Basic realm="test"')
                self.send_header("Content-Length", "0")
                self.end_headers()
                return False

            def do_CONNECT(self):
                requests.append(self.path)
                if not self.is_allowed():
                    return
                host, port = self.path.rsplit(":", 1)
                # Everybody in the network can use this server, so it only connects to the other ones of the test
                if host == "refused.invalid" or int(port) not in ImageServer.ports:
                    self.send_error(403)
                    return
                # The names that do not exist are servers of the test
                host = "127.0.0.1" if host.endswith(".invalid") else host
                with socket.create_connection((host, int(port)), timeout=30) as other:
                    self.send_response(200)
                    self.end_headers()
                    self.wfile.flush()
                    other.settimeout(None)
                    ends = {self.connection: other, other: self.connection}
                    while ends:
                        for end in select_module.select(list(ends), [], [])[0]:
                            data = b""
                            with contextlib.suppress(OSError):
                                data = end.recv(65536)
                                ends[end].sendall(data)
                            if not data:
                                return

            def do_GET(self):
                # The port is optional for a proxy
                self.path = self.path.replace(".invalid:80/", ".invalid/")
                requests.append(self.path)
                if self.path.startswith("http:") and not self.is_allowed():
                    return
                name = self.path.split("?")[0].removeprefix("/")
                if name in redirections:
                    status, location = redirections[name]
                    # The text must not be in the image
                    text = b"It is in another place. " * 100
                    self.send_response(status)
                    if location is not None:
                        self.send_header("Location", location)
                    self.send_header("Content-Length", str(len(text)))
                    self.end_headers()
                    self.wfile.write(text)
                    return
                if name == "closed.tar":
                    # Not even a status
                    return
                if name == "slow.tar":
                    # The rest never comes
                    self.send_response(200)
                    self.send_header("Content-Length",
                                     str(len(images["data.tar"])))
                    self.end_headers()
                    self.wfile.write(images["data.tar"][:50000])
                    self.wfile.flush()
                    self.owner.slow_started.set()
                    stop.wait()
                    return
                if name == "steady.tar":
                    # It takes some seconds, but there is always something new
                    data = images["cli.tar"]
                    self.send_response(200)
                    self.send_header("Content-Length", str(len(data)))
                    self.end_headers()
                    step = len(data) // 8 + 1
                    for i in range(0, len(data), step):
                        self.wfile.write(data[i:i + step])
                        self.wfile.flush()
                        time.sleep(0.7)
                    return
                if name == "chunked.tar":
                    # The length is not known in advance
                    self.protocol_version = "HTTP/1.1"
                    self.send_response(200)
                    self.send_header("Transfer-Encoding", "chunked")
                    self.send_header("Connection", "close")
                    self.end_headers()
                    data = images["cli.tar"]
                    for i in range(0, len(data), 100):
                        self.wfile.write(b"%x\r\n%s\r\n" % (
                            len(data[i:i + 100]), data[i:i + 100]))
                    self.wfile.write(b"0\r\n\r\n")
                    return
                if name == "kept-open.tar":
                    # The last chunks arrive together. Then the server waits for another request, as most do, if the
                    # client does not ask it to close the connection. So nothing more comes, not even its end.
                    self.protocol_version = "HTTP/1.1"
                    self.send_response(200)
                    self.send_header("Transfer-Encoding", "chunked")
                    self.end_headers()
                    data = images["cli.tar"]
                    self.wfile.write(b"%x\r\n%s\r\n" % (
                        len(data) - 20, data[:-20]))
                    self.wfile.flush()
                    time.sleep(1)
                    self.wfile.write(b"a\r\n%s\r\na\r\n%s\r\n0\r\n\r\n" % (
                        data[-20:-10], data[-10:]))
                    self.wfile.flush()
                    if self.headers.get("Connection", "").lower() != "close":
                        stop.wait(120)
                    return
                if name == "incomplete.tar":
                    self.send_response(200)
                    self.send_header("Content-Length",
                                     str(len(images["data.tar"])))
                    self.end_headers()
                    self.wfile.write(images["data.tar"][:1000])
                    return
                if name in ("no-length.tar", "clean-end.tar"):
                    # Only the end of the connection tells that it is complete
                    self.send_response(200)
                    self.end_headers()
                    self.wfile.write(images["cli.tar"])
                    if context and name == "clean-end.tar":
                        # TLS can tell that nothing is missing. Python does not do it when it closes the connection.
                        self.connection.settimeout(5)
                        with contextlib.suppress(OSError):
                            self.connection.unwrap()
                    return
                data = images.get(name)
                self.send_response(404 if data is None else 200)
                self.send_header("Content-Length", str(len(data or b"")))
                self.end_headers()
                self.wfile.write(data or b"")

            def finish(self):
                # Without a version in the request, Python 3.14 does not read the empty line after it. If this arrives
                # when the connection is closed, the client loses the answer. So wait until the client closes it.
                if getattr(self, "request_version", None) == "HTTP/0.9":
                    with contextlib.suppress(OSError):
                        self.wfile.flush()
                        self.connection.shutdown(socket.SHUT_WR)
                        self.connection.settimeout(5)
                        while self.connection.recv(1000):
                            pass
                super().finish()

            def log_message(self, *args):
                pass

        Handler.owner = self
        #: A client has got the first part of slow.tar
        self.slow_started = threading.Event()
        #: The last login for the proxy, and the only one that it accepts
        self.login = self.expected_login = None
        self.stop_event = stop = threading.Event()
        self.server = http.server.ThreadingHTTPServer(("0.0.0.0", 0), Handler)
        self.port = self.server.server_address[1]
        ImageServer.ports.add(self.port)
        self.scheme = "http"
        #: The paths that were requested
        self.requests = requests = []
        #: The status and the Location for the files that are in another place
        self.redirections = redirections = {}
        #: The names that the clients expected to find here
        self.names = names = []
        if context:
            # The handshake is done for one client at a time. If it fails, the server ignores it.
            self.scheme = "https"
            context.sni_callback = lambda socket, name, context: names.append(
                name)
            self.server.socket = context.wrap_socket(
                self.server.socket, server_side=True)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def url(self, name, host=None):
        return f"{self.scheme}://{host or target.server}:{self.port}/{name}"

    def stop(self):
        ImageServer.ports.discard(self.port)
        self.stop_event.set()
        self.server.shutdown()
        self.server.server_close()


# pylint: disable-next=too-many-arguments,too-many-positional-arguments
def make_image(name, program, files=(), arguments=(), tag="latest", more=None, architecture="wasm"):
    """An image as ocre-image makes it. It does not check the program, because some are not valid on purpose."""
    layout = ocre_image.Layout()
    layer = ocre_image.tar([(f"{name}.wasm", program, 0o755), *files])
    descriptor = layout.add(ocre_image.LAYER, layer)
    settings = {"Entrypoint": [f"/{name}.wasm"], **({"Cmd": list(arguments)} if arguments else {}),
                **(more or {})}
    config = layout.add(ocre_image.CONFIG, ocre_image.to_json({
        "os": "wasip1", "architecture": architecture, "created": "2026-12-20T10:00:00Z", "config": settings,
        "rootfs": {"type": "layers", "diff_ids": [ocre_image.digest_of(layer)]}}))
    manifest = layout.add(ocre_image.MANIFEST, ocre_image.to_json({
        "schemaVersion": 2, "mediaType": ocre_image.MANIFEST, "config": config, "layers": [descriptor]}))
    manifest["annotations"] = {ocre_image.NAME_ANNOTATION: f"{name}:{tag}"}
    layout.images = [manifest]
    return layout.to_bytes()


def join_images(*files):
    """One file with the images of all these files"""
    layout = ocre_image.Layout()
    for data in files:
        with tempfile.NamedTemporaryFile() as file:
            file.write(data)
            file.flush()
            other = ocre_image.Layout.read(file.name)
        for image in other.images:
            for part in other.walk(image):
                layout.add(part["mediaType"], other.blobs[part["digest"]])
            layout.images.append(image)
    return layout.to_bytes()


def sign_image(data, *keys):
    """The same file, with a signature for each of these private keys"""
    with tempfile.NamedTemporaryFile() as file:
        file.write(data)
        file.flush()
        layout = ocre_image.Layout.read(file.name)
    for key in keys:
        signatures.add_signature(layout, layout.images[0], key)
    return layout.to_bytes()


def digest_of_image(data):
    """The digest of the only image in a file, and the size of its layer"""
    with tarfile.open(fileobj=io.BytesIO(data)) as archive:
        manifest, = json.load(archive.extractfile("index.json"))["manifests"]
        name = "blobs/sha256/" + manifest["digest"].partition(":")[2]
        return manifest["digest"], json.load(archive.extractfile(name))["layers"][0]["size"]


def setUpModule():
    # If something here fails, Python does not call tearDownModule(), but it does what is in this list, from its end
    for function in (stop_server, target.stop, close_terminals):
        unittest.addModuleCleanup(function)
    try:
        set_up()
    except BaseException:
        target.failed = True
        raise


def set_up():
    global images, server, first, second
    programs = {
        **{name: read_app(name) for name in ("cli", "network", "shared_heap", "sockets", "threads")},
        **INVALID_IMAGES,
        "loop": LOOP,
        "old": OCRE_API,
        "outside": OUTSIDE,
        # The name that the examples of the documentation use
        "hello-world": read_app("cli"),
    }
    images = {f"{name}.tar": make_image(name, program)
              for name, program in programs.items()}
    images["data.tar"] = make_image("data", read_app(
        "cli"), [("data", bytes(range(256)) * 400, 0o644)])
    images["website.tar"] = make_image("website", read_app("cli"), [
        ("web/index.txt", b"index\n", 0o644), ("web/img/a.txt", b"picture\n", 0o644),
        ("data/a.txt", b"from the image\n", 0o644), ("srv/app/data/b.txt", b"deep\n", 0o644)],
        more={"Volumes": {"/data": {}, "/srv/app/data": {}}})
    # Another program, which only writes one word in another way
    other = [("bin/other.wasm", read_app("cli").replace(b"error ", b"OTHER "), 0o755)]
    images["two.tar"] = make_image("two", read_app(
        "cli"), other, arguments=["mkdir", "99", "x"])
    images["cmd.tar"] = make_image("cmd", read_app("cli"), other, more={
        "Entrypoint": [], "Cmd": ["/cmd.wasm", "mkdir", "99", "x"]})
    images["needs.tar"] = make_image("needs", read_app("cli"), arguments=["out", "a b"], more={
        "Env": ["LEVEL=1", "TEXT=a\nb"], "ExposedPorts": {"80/tcp": {}}, "WorkingDir": "/app", "Labels": {
            "title": "A test", "org.project-ocre.need.server": "/dev/server=connection,about=Where to send it",
            "org.project-ocre.need.token": "env=TOKEN", "org.project-ocre.need.led": "/dev/led=pin,out,optional"}})
    images["riscv.tar"] = make_image(
        "riscv", b"\0aot\6\0\0\0" + bytes(100), architecture="riscv64")
    # Another program, so another digest
    images["newer.tar"] = make_image("cli", read_app("cli"), [
                                     ("version", b"2", 0o644)])
    # The same, but nothing of it is there before a test downloads it from a registry
    images["registry.tar"] = make_image(
        "cli", read_app("cli"), [("version", b"3", 0o644)])
    images[URL_FOR_PROXY] = images["cli.tar"]
    # For the containers that are a client
    images["text.txt"] = INVALID_IMAGES["text"]
    server = ImageServer(images)
    target.proxy = f"http://{PROXY_LOGIN}@{target.server}:{server.port}"
    target.start()
    first = target.open_terminal()
    second = target.open_terminal() if target.has_two_terminals else None
    if target.has_network:
        # They can be there from the last time, or from a firmware with images
        for name in ("cli", "hello-world"):
            first.run(f"ocre image rm {name}")
        load_program()
    # This does not test anything
    Terminal.finished.clear()


def load_program():
    output, success = first.run(f"ocre load {server.url('cli.tar')}", 60)
    assert success, output


def stop_server():
    if server:
        server.stop()


def close_terminals():
    for terminal in (first, second):
        if terminal:
            terminal.close()


#: What needs() asks for
needed = set()


def needs(name):
    """Skip a test, or all the ones of a class, if the target does not have this. skips.py has the reasons."""
    needed.add(name)

    def decorator(item):
        function = item.setUp if isinstance(item, type) else item

        @functools.wraps(function)
        def wrapper(self):
            if not getattr(target, name):
                self.skipTest(f"This target does not have {name}")
            function(self)
        if not isinstance(item, type):
            return wrapper
        item.setUp = wrapper
        return item
    return decorator


@contextlib.contextmanager
def serve(handler, kind=socketserver.ThreadingTCPServer, port=0):
    """Run a server of the module socketserver in this computer. Returns its port."""
    with kind(("0.0.0.0", port), handler) as this_server:
        # Otherwise, the end waits for a client that never sends what the handler expects, and nobody sees why
        this_server.daemon_threads = True
        threading.Thread(target=this_server.serve_forever,
                         daemon=True).start()
        try:
            yield this_server.server_address[1]
        finally:
            this_server.shutdown()


class UdpAnswer(socketserver.BaseRequestHandler):
    def handle(self):
        data, udp_socket = self.request
        udp_socket.sendto(b"The server got: " + data, self.client_address)


class NameServer(socketserver.BaseRequestHandler):
    """Knows some names, and answers that there are no others"""

    NAMES = {"one.test": ["192.0.2.1"], "empty.test": []}

    def handle(self):
        query, udp_socket = self.request
        labels, end = [], 12
        while query[end]:
            labels.append(query[end + 1:end + 1 + query[end]].decode())
            end += 1 + query[end]
        addresses = self.NAMES.get(".".join(labels))
        # Only for IPv4
        kind, = struct.unpack("!H", query[end + 1:end + 3])
        answers = [socket.inet_aton(address)
                   for address in addresses or [] if kind == 1]
        status = 0x8180 if addresses is not None else 0x8183
        reply = query[:2] + struct.pack("!5H", status, 1, len(answers), 0, 0)
        reply += query[12:end + 5]
        for answer in answers:
            reply += struct.pack("!3HIH", 0xc00c, 1, 1, 60, len(answer))
            reply += answer
        udp_socket.sendto(reply, self.client_address)


TIMER_OPTIONS = ("The options are every=TIME with after=TIME, or once=TIME. "
                 "A time is a number that is not 0, with us, ms or s")


def receive_bytes(client, size):
    """What the other side sends can arrive in several parts"""
    data = b""
    while len(data) < size:
        part = client.recv(4096)
        if not part:
            break
        data += part
    return data


class TestCase(unittest.TestCase):
    maxDiff = None
    skipped = False

    def setUp(self):
        self.pulled = []
        self.has_proxy = False
        self.addCleanup(self.clean)
        target.before_test()

    def skipTest(self, reason):
        self.skipped = True
        super().skipTest(reason)

    def doCleanups(self):
        # Before the first clean-up, because in each of them this is true again
        self.failed = not self._outcome.success and not self.skipped
        return super().doCleanups()

    def use_proxy(self):
        """Until the end of this case. Then clean() removes it, when the terminal can be used again."""
        self.has_proxy = True
        target.use_proxy()

    def clean(self):
        count = len(Terminal.finished)
        try:
            if self.failed:
                target.failed = True
                if target.has_two_terminals and not second:
                    # It has failed after a restart of a board, which also is not in the network until this is done
                    try:
                        self.open_second()
                    except Exception as e:
                        raise Ended(
                            "The second terminal does not come back") from e
                # Something can still be running in the terminals
                for terminal in filter(None, (first, second)):
                    terminal.type(CTRL_X + "d")
                    terminal.wait(0.3)
                    terminal.type(CTRL_C)
                    terminal.wait(1)
                    try:
                        terminal.synchronize()
                        terminal.run("ocre version", 5)
                    except AssertionError as e:
                        raise Ended(
                            "The terminal cannot be used anymore") from e
            if self.has_proxy:
                target.forget_proxy()
            for name in self.containers():
                first.run(f"ocre kill {name}")
                first.run(f"ocre rm {name}")
            for name in self.volumes():
                first.run(f"ocre volume rm {name}")
            for name in self.pulled:
                first.run(f"ocre image rm {name}")
            if self.failed:
                # The case did not remove its own ones. With a flash, the next run would find them.
                for name in self.images():
                    if name != "cli:latest":
                        first.run(f"ocre image rm {name}")
            self.assertEqual({}, self.containers())
            self.assertEqual([], self.volumes())
        except Ended:
            # Nothing else can work
            self._outcome.result.stop()
            raise
        finally:
            # Only what the tests do counts as tested
            del Terminal.finished[count:]

    def open_second(self):
        # A board needs some time for this
        global second
        if not second and target.has_two_terminals:
            second = target.open_terminal()

    def restart_device(self):
        global first, second
        first, second = target.crash(first, second)
        self.open_second()

    def read_files_again(self):
        """After this, Ocre has seen what the test has changed in its files"""
        if not target.reads_files_again:
            self.restart_device()

    @staticmethod
    def path_to_save():
        """A file for `ocre save`. With the remote control, it is not on the device."""
        if target.has_redirection:
            return "saved.tar"
        return f"{target.make_directory(first, 'saved')}/saved.tar"

    def ok(self, command, terminal=None, timeout=20):
        """Run a command that has to succeed. Returns its output."""
        output, success = (terminal or first).run(command, timeout)
        self.assertTrue(success, f"{command}: {output}")
        return output

    def fails(self, command, message):
        """Run a command that has to fail, and tell why"""
        output, success = first.run(command)
        self.assertFalse(success, f"{command}: {output}")
        self.assertIn(message, output)

    def refuses(self, command, line):
        """Run a command that has to fail, and that only tells why. This is the same on all the systems."""
        output, success = first.run(command)
        # Only Linux shows the progress of a download, in one line
        output = re.sub(r"^( *\d+%)+\n", "", output, flags=re.MULTILINE)
        self.assertFalse(success, f"{command}: {output}")
        self.assertEqual(f"{line}\n", output)

    def containers(self, terminal=None):
        lines = self.ok("ocre ps", terminal).splitlines()
        self.assertEqual("ID\tSTATUS\tIMAGE", lines[0])
        return {name: (status.strip(), image) for name, status, image in (line.split("\t") for line in lines[1:])}

    def images(self):
        """The digest and the size of each image, by its complete name"""
        lines = self.ok("ocre image ls --porcelain").splitlines()
        return {name: (digest, int(size)) for name, size, digest, _, _ in (line.split("\t") for line in lines)}

    def volumes(self):
        lines = self.ok("ocre volume ls").splitlines()
        self.assertEqual("NAME", lines[0])
        return sorted(lines[1:])

    def pull(self, name):
        """Download a program that is only for this test"""
        self.pulled.append(name)
        self.ok(f"ocre load {server.url(name + '.tar')}")

    def wait_until_ready(self, name="c"):
        """Wait until the program has written this. Then the handler is there."""
        for _ in range(100):
            if "ready\n" in self.ok(f"ocre logs {name}"):
                return
            first.wait(0.1)
        self.fail("The program is not ready")

    def wait_until_running(self, name="c"):
        """Wait for a container that a command in another terminal creates and starts"""
        for _ in range(100):
            if self.containers().get(name, ("",))[0] == "RUNNING":
                return
            first.wait(0.1)
        self.fail(f"'{name}' does not run")

    def assertStatus(self, expected, name, terminal=None):
        self.assertEqual((expected, "cli"),
                         self.containers(terminal)[name])

    def wait_for_log(self, name, text, terminal=None):
        for _ in range(100):
            output = self.ok(f"ocre logs {name}", terminal)
            if output == text:
                return
            first.wait(0.1)
        self.assertEqual(text, output, f"The log of '{name}'")

    def run_and_wait(self, arguments):
        """Run a container. Returns its output and how it ended."""
        output, _ = first.run(f"ocre run -n c {arguments}")
        status = self.ok("ocre wait c")
        self.ok("ocre rm c")
        return output, status


class General(TestCase):
    def test_version(self):
        output = self.ok("ocre version")
        self.assertRegex(output, r"^Ocre version: \d+\.\d+")
        self.assertIn(f"\nMode: {target.mode}\n", output)
        # Not the name of a tag
        self.assertRegex(output, r"\nCommit ID: [0-9a-f]{40}(-dirty)?\n")
        for text in ("Build information: ", "Build date: "):
            self.assertIn(f"\n{text}", output)

    @needs("has_start_messages")
    def test_start_messages(self):
        # Our firmware always has the remote control. Most users never create the file, so this must not look like an error.
        self.assertIn("The remote control is off, because there is no file '/lfs/ocre.key'",
                      target.console.raw.decode(errors="replace"))

    def test_verbose(self):
        self.assertIn("ID\tSTATUS\tIMAGE\n", self.ok("ocre -v ps"))
        output = self.ok("ocre -v run -n c cli out hello")
        self.assertIn(target.verbose_message, output)
        self.assertIn("hello\n", output)
        # The messages are only for the user
        self.assertEqual("hello\n", self.ok("ocre logs c"))
        self.ok("ocre rm c")
        self.assertEqual("hello\n", self.ok(
            "ocre run --rm cli out hello"))

    def test_wait_for_the_output(self):
        # A program can ask if it is possible to write, before it does
        self.assertEqual("writable\n", self.ok(
            "ocre run --rm cli writable"))
        # Also when nobody sees it
        self.ok("ocre run -d -n c cli writable")
        self.assertEqual("0\n", self.ok("ocre wait c"))
        self.assertEqual("writable\n", self.ok("ocre logs c"))
        self.ok("ocre rm c")

    def test_long_forms(self):
        self.assertEqual("c\n", self.ok(
            "ocre container create -n c cli out hello"))
        self.assertEqual("hello\n", self.ok("ocre container start c"))
        self.assertEqual("0\n", self.ok("ocre container wait c"))
        self.assertEqual("hello\n", self.ok("ocre container logs c"))
        self.assertEqual(self.ok("ocre ps"), self.ok("ocre container ps"))
        # As with Docker. Here, it changes nothing.
        for options in ("-a", "--all", "-a --all"):
            self.assertEqual(self.ok("ocre ps"), self.ok(f"ocre ps {options}"))
        self.assertEqual("c\n", self.ok("ocre container rm c"))
        self.assertEqual("c\n", self.ok(
            "ocre container run -d -n c cli wait"))
        self.assertEqual("c\n", self.ok("ocre container pause c"))
        self.assertEqual("c\n", self.ok("ocre container unpause c"))
        self.assertEqual("c\n", self.ok("ocre container kill c"))
        self.assertEqual("137\n", self.ok("ocre container wait c"))
        self.fails("ocre container attach c", "is not running")
        self.ok("ocre container start c")
        first.start_command("ocre container attach c")
        first.expect("Ctrl-C kills it.\n")
        first.wait(0.3)
        first.type(CTRL_C)
        self.assertTrue(first.finish_command()[1])
        self.assertEqual("137\n", self.ok("ocre wait c"))
        self.assertEqual(self.ok("ocre images"), self.ok("ocre image ls"))

    def test_help(self):
        for command in ("ocre help", "ocre container help", "ocre image help", "ocre volume help"):
            self.assertIn("Usage: ", self.ok(command), command)
        for command in ("ocre", "ocre container", "ocre image", "ocre volume"):
            self.assertIn("Usage: ", first.run(command)[0], command)
        # The documentation has all the options that the help of a command shows, and no other ones
        page = documented_commands()
        for command in ("create", "run"):
            output = first.run(f"ocre {command}")[0]
            shown = Page(f"### `container {command}`\n```\n{output}\n```\n")
            self.assertEqual(page.commands[f"container {command}"],
                             shown.commands[f"container {command}"], command)

    @needs("has_network")
    def test_examples(self):
        # The ones at the end of the page, in this order
        page = (ROOT / "docs/using/cli/ocre.md").read_text(encoding="utf-8")
        section = page.split("\n## Examples\n")[1]
        commands = [line for line in section.split("```sh\n")[1].split("```")[0].splitlines()
                    if line.startswith("ocre ")]
        images["hello.tar"] = make_image("hello", read_app("cli"), tag="1.0")
        self.addCleanup(images.pop, "hello.tar")
        self.pulled.append("hello:1.0")
        registry = Registry(target.server)
        self.addCleanup(registry.stop)
        path = "project-ocre/samples/hello-world:0.9"
        digest = registry.add(path, images["hello.tar"])
        name = f"{registry.host}/{path}"
        self.addCleanup(first.run, f"ocre image rm {name}")
        expected = {
            "pull": f"{digest}\n",
            "load": "Loaded hello:1.0\n",
            "images": "\nhello:1.0 ",
            "run": "mycontainer\n",
            "ps": "\thello:1.0\n",
            "wait": "0\n",
            "rm": "mycontainer\n",
        }
        self.assertEqual(list(expected), [command.split()[1]
                         for command in commands])
        for command in commands:
            # The image of the page is not there before the release
            command = command.replace(
                f"ocre pull ghcr.io/{path}", f"ocre pull --plain-http {name}")
            output = self.ok(command.replace(
                "hello.tar", server.url("hello.tar")), timeout=60)
            self.assertIn(expected[command.split()[1]], output, command)

    def test_porcelain(self):
        # For scripts: the same as the lists for people, without a header, and with a format that does not change
        self.assertEqual("", self.ok("ocre ps --porcelain"))
        self.ok("ocre run -d -n c -v data:/data cli wait")
        self.ok("ocre create -n other cli")
        self.assertEqual(["c\tRUNNING\tcli\t1", "other\tCREATED\tcli\t0"],
                         sorted(self.ok("ocre ps --porcelain").splitlines()))
        self.assertEqual("other\tCREATED\tcli\t0\n",
                         self.ok("ocre ps --porcelain other"))
        lines = self.ok("ocre image ls --porcelain").splitlines()
        self.assertEqual(self.images(), {name: (digest, int(size))
                         for name, size, digest, _, _ in (line.split("\t") for line in lines)})
        self.assertEqual(self.volumes(),
                         sorted(self.ok("ocre volume ls --porcelain").splitlines()))
        self.assertIn("data", self.volumes())
        self.refuses("ocre ps --porcelain missing",
                     "Failed to get container: Container 'missing' does not exist")

    def test_service_commands(self):
        if not target.has_service_commands:
            for command in ("ocre boot", "ocre shutdown"):
                self.fails(command, f"{command}'\n")
            return
        self.ok("ocre run -d -n c --restart always cli wait")
        self.ok("ocre run -d -n other cli wait")
        # Nothing happens to the ones that are running
        self.assertEqual("", self.ok("ocre boot"))
        self.assertStatus("RUNNING", "c")
        for command in ("boot", "shutdown", "help", "version"):
            self.fails(f"ocre -v -v {command}",
                       "'-v' can be set only once")
        self.assertStatus("RUNNING", "c")
        self.assertEqual("", self.ok("ocre shutdown"))
        self.assertStatus("STOPPED", "c")
        self.assertStatus("STOPPED", "other")
        self.assertEqual("143\n", self.ok("ocre wait other"))
        self.assertEqual("Starting container 'c'\n", self.ok("ocre boot"))
        self.assertStatus("RUNNING", "c")
        self.assertStatus("STOPPED", "other")
        for command in ("boot", "shutdown"):
            self.fails(f"ocre {command} c", "does not take arguments")
            self.assertIn(f"  {command} ", first.run("ocre help")[0])

    @needs("can_signal_processes")
    def test_full_disk(self):
        # A script must not take a part of a list for all of it
        self.ok("ocre create -d -n c cli wait")
        for command in ("version", "ps", "ps --porcelain", "images", "image ls --porcelain", "volume ls"):
            with self.subTest(command):
                self.fails(f"ocre {command} > /dev/full",
                           "Failed to write the output: No space left on device")
        for command in ("save cli", "save -o /dev/full cli"):
            with self.subTest(command):
                self.fails(f"ocre {command} > /dev/full",
                           "No space left on device")

    def test_invalid_commands(self):
        cases = {
            "ocre nothing": "ocre nothing'\n",
            "ocre container nothing": "ocre container nothing'\n",
            "ocre image nothing": "ocre image nothing'\n",
            "ocre volume nothing": "ocre volume nothing'\n",
            "ocre volume ls a": "does not take arguments",
            "ocre volume rm": "requires exactly one argument",
            "ocre volume rm a b": "requires exactly one argument",
            "ocre volume rm nothing": "Volume 'nothing' does not exist",
            "ocre volume rm ../images": "Invalid characters in volume name",
            "ocre -x": "Invalid option",
            # Where these exist, they are only valid before everything else, and "ocre" already has them here
            "ocre -H a ps": "Invalid option",
            "ocre -w a ps": "Invalid option",
            "ocre -v -v ps": "'-v' can be set only once",
            "ocre ps nothing": "Failed to get container: Container 'nothing' does not exist\n",
            "ocre ps a b": "requires at most one argument",
            "ocre ps -x": "Invalid option '-x'",
            "ocre ps -a nothing": "Failed to get container: Container 'nothing' does not exist\n",
            "ocre images a b": "requires at most one argument",
            "ocre image rm": "requires at least one argument",
            "ocre logs -x c": "Invalid option '-x'",
            "ocre logs --all c": "Invalid option '--all'",
            "ocre logs -f": "requires exactly one argument",
            "ocre attach --nothing c": "Invalid option",
            "ocre attach --detach-keys": "Option '--detach-keys' needs a value",
            "ocre attach -x c": "Invalid option '-x'",
            "ocre stop -t": "Option '-t' needs a value",
            "ocre load a b": "loads one file",
        }
        for command in ("start", "stop", "kill", "pause", "unpause", "wait", "rm", "logs", "attach"):
            message = "requires exactly one argument"
            cases[f"ocre {command}"] = message
            cases[f"ocre {command} a b"] = message
            cases[f"ocre container {command}"] = message
            message = "Failed to get container: Container 'nothing' does not exist\n"
            cases[f"ocre {command} nothing"] = message
        for command, message in cases.items():
            with self.subTest(command):
                self.fails(command, message)

    def test_invalid_options(self):
        cases = {
            "": "requires arguments",
            "-d": "requires at least one non option argument",
            "-x cli": "Invalid option '-x'",
            "--nothing cli": "Invalid option '--nothing'",
            "-n": "Option '-n' needs a value",
            "--restart": "Option '--restart' needs a value",
            "-i -i cli": "can be set only once",
            "-n A cli": "Invalid characters in container ID 'A'",
            "A": "'A'",
            ".a": "'.a'",
            "-d -d cli": "can be set only once",
            "-n a -n b cli": "can be set only once",
            "-r a -r b cli": "can be set only once",
            "--rm --rm cli": "can be set only once",
            "--restart no --restart no cli": "can be set only once",
            "-d --restart nothing cli":
                "Failed to create container: Invalid restart policy 'nothing'. Valid are no, "
                "on-failure[:MAX_RETRIES], always and unless-stopped\n",
            "-r nothing cli": "Failed to create container: There is no runtime engine 'nothing'\n",
            "-v A:/b cli": "source must be absolute path or the name of a volume",
            "-v a/b:/b cli": "source must be absolute path or the name of a volume",
            "-v .a:/b cli": "source must be absolute path or the name of a volume",
            "-v a:b cli": "destination must be absolute path",
            "-v a:/ cli": "destination must not be '/'",
            "-v /a cli": "must be <source>:<destination>[:ro]",
            "-v /a:/b:rw cli": "the only option is 'ro'",
            "-v /a:/:ro cli": "destination must not be '/'",
            "-v /a:b cli": "destination must be absolute path",
            "-v /a:/ cli": "destination must not be '/'",
            "-D": "Option '-D' needs a value",
            "-D /a cli": "must be PATH=DRIVER[,OPTION[=VALUE]]...",
            "-D a=null cli": "path must be absolute",
            "-D /a=nothing cli": "Failed to create container: There is no driver 'nothing'\n",
            "-D /a=null,nothing=1 cli":
                "Failed to create container: The driver 'null' does not have the option 'nothing'\n",
            "-D /a=timer,every=x cli": f"Failed to create container: {TIMER_OPTIONS}\n",
            "-D /a=null -D /a=null cli": "Failed to create container: Something else is mounted on '/a'\n",
        }
        for command in ("create", "run"):
            for options, message in cases.items():
                with self.subTest(f"{command} {options}"):
                    self.fails(f"ocre {command} {options}", message)
        self.assertEqual({}, self.containers())
        self.assertEqual([], self.volumes())


class Images(TestCase):
    def assertImage(self, name, data):
        self.assertEqual(digest_of_image(
            data), self.images()[f"{name}:latest"])

    @needs("has_network")
    def test_load(self):
        url = server.url("data.tar")
        for _ in range(2):
            # The second time, it is already there, and this is fine
            output = self.ok(f"ocre load {url}", timeout=60)
            self.assertEqual("Loaded data:latest\n",
                             re.sub(r"^( *\d+%)+\n", "", output))
            self.assertImage("data", images["data.tar"])
        digest, size = digest_of_image(images["data.tar"])
        digest, size = digest[7:19], (size + 512) // 1024
        line = f"data:latest  {digest}  wasip1/wasm  {size} KB  2026-12-20\n"
        self.assertEqual("NAME         DIGEST        PLATFORM     SIZE    CREATED\n" + line,
                         self.ok("ocre image ls data"))
        self.ok("ocre image rm data")
        self.assertNotIn("data:latest", self.images())

    @needs("has_network")
    def test_pull_with_another_name(self):
        self.ok(f"ocre load -t other {server.url('cli.tar')}")
        self.assertImage("other", images["cli.tar"])
        self.assertEqual("hello\n", self.ok(
            "ocre run --rm other out hello"))
        self.ok("ocre image rm other")

    @needs("has_network")
    def test_pull_in_chunks(self):
        self.ok(f"ocre load -t chunked {server.url('chunked.tar')}")
        self.assertImage("chunked", images["cli.tar"])
        self.ok("ocre image rm chunked")
        self.ok(
            f"ocre load -t kept-open {server.url('kept-open.tar')}", timeout=60)
        self.assertImage("kept-open", images["cli.tar"])
        self.ok("ocre image rm kept-open")

    @needs("has_network")
    def test_pull_slowly(self):
        self.ok(f"ocre load -t steady {server.url('steady.tar')}", timeout=60)
        self.assertImage("steady", images["cli.tar"])
        self.ok("ocre image rm steady")

    @needs("has_proxy")
    @needs("has_network")
    def test_pull_with_proxy(self):
        self.use_proxy()
        self.addCleanup(server.redirections.clear)
        self.addCleanup(setattr, server, "expected_login", None)
        # This server does not exist, so only the proxy can answer. All the other downloads do not use it, because of
        # "no_proxy". After a redirection, this can change.
        for url in (URL_FOR_PROXY, server.url("to-proxy"), "http://ocre.invalid/from-proxy"):
            with self.subTest(url):
                server.redirections["to-proxy"] = (302, URL_FOR_PROXY)
                server.redirections["http://ocre.invalid/from-proxy"] = (
                    302, server.url("cli.tar"))
                server.login = None
                self.ok(f"ocre load -t proxy {url}")
                self.assertImage("proxy", images["cli.tar"])
                self.assertEqual(PROXY_LOGIN_SENT, server.login)
                self.assertEqual(
                    "/cli.tar" if "from" in url else URL_FOR_PROXY, server.requests[-1])
                self.ok("ocre image rm proxy")
        # This is not valid, so the proxy must not get it
        server.redirections["to-proxy"] = (302, "http://")
        self.fails(
            f"ocre load -t proxy {server.url('to-proxy')}", "Failed to load image: ")
        self.assertEqual("/to-proxy", server.requests[-1])
        server.expected_login = "Basic other"
        self.fails(f"ocre load -t proxy {URL_FOR_PROXY}",
                   "The proxy needs another user or password")

    @needs("has_network")
    def test_pull_fails(self):
        before = self.images()
        not_complete = "The answer of the server is not complete, or not valid"
        for url, reason in {
                server.url("missing.tar"): "The server answered with the status 404",
                server.url("closed.tar"): not_complete,
                server.url("incomplete.tar"): not_complete,
                f"http://{target.server}:1/x.tar": f"Failed to connect to '{target.server}': Connection refused",
                f"ftp://{target.server}/x.tar": target.only_http}.items():
            with self.subTest(url):
                self.refuses(f"ocre load {url}",
                             f"Failed to load image: {reason}")
        url = server.url("cli.tar")
        self.fails(f"ocre load -t ../x {url}",
                   "'../x' is not a name of an image")
        self.fails("ocre load nothing", "Failed to open 'nothing'")
        self.assertEqual(before, self.images())

    @needs("has_network")
    def test_invalid_images(self):
        self.ok("ocre run -d -n other cli wait")
        for name, program in INVALID_IMAGES.items():
            with self.subTest(name):
                url = server.url(f"{name}.tar")
                if not program.startswith(HEADER):
                    # The first bytes already tell that it is not a program
                    self.fails(f"ocre load {url}", "Failed to load image: ")
                    self.assertNotIn(f"{name}:latest", self.images())
                    continue
                self.ok(f"ocre load {url}")
                _, success = first.run(f"ocre run -n c {name}")
                if "c" in self.containers():
                    # It was only found out when it started
                    self.assertNotEqual("RUNNING", self.containers()["c"][0])
                    self.assertNotEqual("0\n", first.run("ocre wait c")[0])
                    self.ok("ocre rm c")
                else:
                    self.assertFalse(success)
                self.ok(f"ocre image rm {name}")
        self.assertStatus("RUNNING", "other")

    @needs("has_network")
    def test_remove_used_image(self):
        # Another image than "cli", because the last name of an image can never be removed while a container uses it
        self.ok(f"ocre load -t used {server.url('data.tar')}", timeout=60)
        message = "Failed to remove image: Image 'used' is used by container 'c'"
        self.ok("ocre run -d -n c used out hello wait")
        self.refuses("ocre image rm used", message)
        self.ok("ocre kill c")
        self.refuses("ocre image rm used", message)
        # So it can be started again
        self.ok("ocre start c")
        self.ok("ocre kill c")
        self.ok("ocre rm c")
        self.ok("ocre image rm used")
        self.assertNotIn("used:latest", self.images())

    @needs("has_network")
    def test_files(self):
        self.pull("website")
        warnings = "".join(f"Warning: The container cannot write in '{path}'. Use '-v NAME:{path}', or '-k filesystem'\n"
                           for path in ("/data", "/srv/app/data"))
        self.assertEqual(warnings + "index.txt\nimg\npicture\nfrom the image\nerror 69\nerror 69\nerror 20\n", self.ok(
            "ocre run --rm website ls /web read /web/img/a.txt read /data/a.txt "
            "mkdir 3 web/new mkdir 3 data/new mkdir 3 web/img"))
        # What the user gives is inside of it, or hides it
        self.assertEqual(warnings + "index\nnew\n", self.ok(
            "ocre run --rm -v up:/web/img website read /web/index.txt write /web/img/b.txt new read /web/img/b.txt"))
        self.assertEqual((warnings, "104\n"), self.run_and_wait(
            "-v up:/web website read /web/index.txt"))
        self.assertEqual((warnings, "104\n"), self.run_and_wait(
            "website write /web/index.txt x"))
        self.fails("ocre run --rm -D /x=image website",
                   "The driver 'image' cannot be chosen")

    @needs("has_network")
    def test_entrypoint(self):
        """The same as with Docker"""
        for name in ("two", "cmd"):
            self.pull(name)
        for options, expected in (("two", "error 08\n"),
                                  ("two out a", "a\n"),
                                  # The default arguments are not for the other program
                                  ("--entrypoint /bin/other.wasm two", ""),
                                  ("--entrypoint bin/other.wasm two mkdir 99 x",
                                   "OTHER 08\n"),
                                  ("--entrypoint /two.wasm two mkdir 99 x",
                                   "error 08\n"),
                                  ('--entrypoint "" two /bin/other.wasm mkdir 99 x',
                                   "OTHER 08\n"),
                                  # Without ENTRYPOINT, the arguments replace the program too
                                  ("cmd", "error 08\n"),
                                  ("cmd /bin/other.wasm mkdir 99 x", "OTHER 08\n"),
                                  ("--entrypoint /bin/other.wasm cmd mkdir 99 x", "OTHER 08\n")):
            with self.subTest(options):
                self.assertEqual(expected, self.ok(f"ocre run --rm {options}"))
        for options, message in (("--entrypoint /no.wasm two", "The image has no file '/no.wasm'. It has: '/two.wasm'"),
                                 ("cmd mkdir 99 x",
                                  "The image has no file '/mkdir'. It has: '/cmd.wasm'"),
                                 ('--entrypoint "" two', "There is no program to run. Without an entrypoint, the first "
                                  "argument is the program")):
            with self.subTest(options):
                self.fails(
                    f"ocre create -n c {options}", f"Failed to create container: {message}")
        # It stays with the container
        self.ok("ocre create -n c --entrypoint /bin/other.wasm two mkdir 99 x")
        for _ in range(2):
            self.ok("ocre start c")
            self.assertEqual("0\n", self.ok("ocre wait c"))
            self.assertEqual("OTHER 08\n", self.ok("ocre logs c"))

    @needs("has_network")
    def test_volumes_of_image(self):
        self.pull("website")
        options = "-v data:/data -v deep:/srv/app/data"
        self.assertEqual("from the image\ndeep\nmine\n", self.ok(
            f"ocre run --rm {options} website read /data/a.txt read /srv/app/data/b.txt "
            "write /data/a.txt mine read /data/a.txt"))
        # The copy is only made once
        self.assertEqual("mine\n", self.ok(
            f"ocre run --rm {options} website read /data/a.txt"))
        # Also if the program has removed everything, because it does not want these files anymore
        self.ok("ocre run -d -n empty -v new:/data website delete /data/a.txt")
        self.assertEqual("0\n", self.ok("ocre wait empty"))
        self.ok("ocre start empty")
        self.assertEqual("104\n", self.ok("ocre wait empty"))
        # Its own copy, which stays with the container
        # The shell of Zephyr does not take more arguments than this
        self.ok("ocre create -n c -k filesystem website read /data/a.txt read /srv/app/data/b.txt "
                "write /data/a.txt own write /srv/app/data/b.txt own read /web/index.txt")
        for data in ("from the image\ndeep\n", "own\nown\n"):
            self.ok("ocre start c")
            self.assertEqual("0\n", self.ok("ocre wait c"))
            self.assertEqual(f"{data}index\n", self.ok("ocre logs c"))
        self.assertEqual("own\n", self.ok(
            "ocre run --rm -k filesystem website write /a.txt own read /a.txt"))

    @needs("has_network")
    def test_volumes_that_the_image_does_not_have(self):
        self.pull("website")
        read_only = "ocre run --rm -v web:/web:ro website read /web/img/a.txt"
        for _ in range(2):
            # It reads the image, and the volume stays empty
            self.assertIn("picture\n", self.ok(read_only))
            self.assertEqual(("", "104\n"), self.run_and_wait(
                "-v web:/x cli read /x/index.txt"))
        self.assertIn("picture\n", self.ok(
            "ocre run --rm -v web:/web website read /web/img/a.txt write /web/img/a.txt mine"))
        self.assertIn("mine\n", self.ok(read_only))
        self.assertEqual("index\n", self.ok(
            "ocre run --rm -v web:/x cli read /x/index.txt"))
        self.assertIn("The container cannot write in '/data', because it is mounted with 'ro'\n", self.ok(
            "ocre run --rm -v data:/data:ro website read /data/a.txt"))

    @needs("has_network")
    def test_inspect(self):
        self.pull("needs")
        digest, _ = digest_of_image(images["needs.tar"])
        fields = [line.split(": ", 1) for line in self.ok(
            "ocre image inspect needs").splitlines()]
        for field, value in (("name", "needs:latest"), ("digest", digest), ("platform", "wasip1/wasm"),
                             ("runtime", "wamr/wasip1"), ("created",
                                                          "2026-12-20T10:00:00Z"),
                             ("program", "/needs.wasm"), ("program_size",
                                                          str(len(read_app("cli")))),
                             ("entrypoint", "/needs.wasm"), ("cmd",
                                                             "out"), ("cmd", "a b"), ("env", "LEVEL=1"),
                             ("env", r"TEXT=a\nb"), ("port",
                                                     "80/tcp"), ("label", "title=A test"),
                             ("need", "token=env=TOKEN"),
                             ("need", "server=/dev/server=connection,about=Where to send it")):
            self.assertIn([field, value], fields)
        self.assertEqual("out\na b\n", self.ok(
            "ocre image inspect -f cmd needs"))
        self.assertEqual("", self.ok("ocre image inspect -f volume needs"))
        self.assertEqual("needs:latest\n", self.ok(
            f"ocre image inspect -f name {digest}"))
        self.assertEqual("", self.ok("ocre image inspect -f nothing needs"))
        self.fails("ocre image inspect missing",
                   "Image 'missing:latest' does not exist")

    @needs("has_network")
    def test_needs(self):
        self.pull("needs")
        self.fails("ocre run --rm needs", "For example:\n  ocre run -D /dev/server=tcp_client,dst=HOST,port=PORT "
                   "-e TOKEN=VALUE needs\n")
        self.fails("ocre run --rm --no-need server needs",
                   "ocre run -e TOKEN=VALUE needs\n")
        self.fails("ocre run --rm --no-need nothing needs",
                   "The image has no need 'nothing'")
        warning = "Warning: The image can also use 'led': /dev/led, pin,out\n"
        self.assertEqual(f"{warning}a b\n", self.ok(
            "ocre run --rm --no-need server -e TOKEN=1 needs"))
        # The arguments of the user are instead of the ones of the image
        self.assertEqual("c\n", self.ok(
            "ocre run --rm --no-need all needs out c"))
        self.ok("ocre create -n c --no-need all needs")
        self.ok("ocre start c")
        self.assertEqual("0\n", self.ok("ocre wait c"))
        self.assertEqual("a b\n", self.ok("ocre logs c"))

    @needs("has_network")
    def test_second_fails(self):
        """The images before it are stored, and the user knows which ones"""
        broken = make_image("broken", read_app("cli"), more={
                            "Entrypoint": ["/missing.wasm"]})
        images["both.tar"] = join_images(images["data.tar"], broken)
        self.addCleanup(images.pop, "both.tar")
        output, success = first.run(
            f"ocre load {server.url('both.tar')}", timeout=60)
        self.assertFalse(success)
        self.assertIn("Loaded data:latest\n", output)
        self.assertIn("Failed to load image: ", output)
        self.assertImage("data", images["data.tar"])
        self.assertNotIn("broken:latest", self.images())
        self.ok("ocre image rm data")

    @needs("has_network")
    def test_save(self):
        for name in ("website", "needs"):
            self.pull(name)
        before = self.images()
        name = self.path_to_save()
        self.ok(f"ocre image save -o {name} website needs", timeout=60)
        for image in ("website", "needs"):
            self.ok(f"ocre image rm {image}")
        self.assertEqual("Loaded website:latest\nLoaded needs:latest\n", self.ok(
            f"ocre load -i {name}", timeout=60))
        self.assertEqual(before, self.images())
        self.fails(f"ocre image load -t other {name}", "2 images")
        self.ok(f"ocre save -o {name} needs", timeout=60)
        self.ok(f"ocre image load -t other {name}", timeout=60)
        self.assertEqual(before["needs:latest"], self.images()["other:latest"])
        self.ok("ocre image rm other")
        self.fails(f"ocre save -o {name} missing",
                   "Image 'missing:latest' does not exist")
        if target.has_redirection:
            self.ok("ocre save website | ocre load -t again")
            self.assertEqual(before["website:latest"],
                             self.images()["again:latest"])
            self.ok("ocre image rm again")

    @needs("has_network")
    def test_names(self):
        self.pull("needs")
        digest, size = digest_of_image(images["needs.tar"])
        self.ok("ocre image tag needs localhost/other:1.0")
        self.assertEqual((digest, size), self.images()["localhost/other:1.0"])
        self.assertIn(digest, self.ok("ocre image ls --digests needs"))
        names = self.ok("ocre image ls -q").splitlines()
        self.assertIn("needs:latest", names)
        self.assertIn("localhost/other:1.0", names)
        # The image is there until its last name is removed
        self.ok("ocre image rm needs")
        self.assertEqual((digest, size), self.images()["localhost/other:1.0"])
        self.ok(f"ocre image rm {digest[:19]}")
        self.assertNotIn("localhost/other:1.0", self.images())
        self.fails("ocre image tag missing other",
                   "Image 'missing:latest' does not exist")

    @needs("has_network")
    def test_prune(self):
        self.addCleanup(load_program)
        # A board keeps its images, so there can be one of an earlier run
        self.ok("ocre image prune")
        self.assertEqual("0 images, 0 B\n", self.ok("ocre image prune"))
        self.ok("ocre run -d -n c cli wait")
        old, _ = digest_of_image(images["cli.tar"])
        # The name goes to a new version, but the container keeps the old one
        self.ok(f"ocre load {server.url('newer.tar')}")
        self.assertImage("cli", images["newer.tar"])
        self.assertIn("<none>", self.ok("ocre image ls"))
        self.assertEqual("0 images, 0 B\n", self.ok("ocre image prune"))
        self.ok("ocre kill c")
        self.ok("ocre rm c")
        size = digest_of_image(images["cli.tar"])[1]
        pruned = f"{old[:19]}\n1 image, {(size + 512) // 1024} KB\n"
        self.assertEqual(pruned, self.ok("ocre image prune -n"))
        self.assertEqual(pruned, self.ok("ocre image prune"))
        self.assertNotIn("<none>", self.ok("ocre image ls"))
        # Now also the ones with a name
        self.ok("ocre image tag cli second")
        self.ok("ocre create -n c second")
        self.pull("needs")
        self.assertIn("needs:latest", self.ok(
            "ocre image prune -a").splitlines())
        self.assertEqual({"cli:latest", "second:latest"}, {
                         *self.images()} & {"cli:latest", "second:latest"})
        self.assertNotIn("needs:latest", self.images())
        self.ok("ocre rm c")
        self.ok("ocre image rm second")

    @needs("has_network")
    def test_platform(self):
        url = server.url("riscv.tar")
        self.fails(f"ocre load {url}", "wasip1/riscv64")
        self.ok(f"ocre load --platform wasip1/riscv64 {url}")
        self.assertEqual("wasip1/riscv64\n",
                         self.ok("ocre image inspect -f platform riscv"))
        self.fails("ocre run --rm riscv",
                   "The image has wasip1/riscv64. Ocre runs: ")
        self.ok("ocre image rm riscv")

    def test_missing_image(self):
        for command in ("create", "run", "run -d", "run --rm"):
            self.refuses(f"ocre {command} -n c missing", "Failed to create container: There is no local image 'missing'. "
                         "To download one, give the full name, such as ghcr.io/user/missing")
        missing = "Image 'missing:latest' does not exist"
        self.refuses("ocre image rm missing",
                     f"Failed to remove image: {missing}")
        self.refuses("ocre image ls missing",
                     f"Failed to get image: {missing}")
        self.assertEqual({}, self.containers())


@needs("can_take_connections")
class BusyNetwork(TestCase):
    """The firmware has a fixed number of connections, and each one keeps its place for a moment after its end"""

    def setUp(self):
        super().setUp()
        self.load = f"ocre load -t new {server.url('cli.tar')}"
        self.addCleanup(first.run, "ocre image rm new")
        self.addCleanup(first.run, "take_connections")

    def take(self, milliseconds):
        self.assertGreater(
            int(self.ok(f"take_connections {milliseconds}")), 0)

    def test_wait_for_connection(self):
        start = time.monotonic()
        self.take(3000)
        # Otherwise, they could be free again before the download begins
        self.assertLess(time.monotonic() - start, 2,
                        "The firmware is too slow for this test")
        self.ok(self.load)
        self.assertGreater(time.monotonic() - start, 2.9)

    def test_no_connection(self):
        self.take(60000)
        self.fails(
            self.load, "Failed to load image: All the connections of this firmware are in use. Try again later, or ")
        self.ok("take_connections")
        self.ok(self.load)


class Redirections(TestCase):
    """Images that are in another place"""

    def setUp(self):
        super().setUp()
        server.requests.clear()
        self.addCleanup(server.redirections.clear)
        # If a test fails, the next one can still use this name
        self.addCleanup(lambda: first.run("ocre image rm moved"))

    def assertPulled(self, path, requests):
        self.ok(f"ocre load -t moved {server.url(path)}")
        self.assertEqual(digest_of_image(
            images["cli.tar"]), self.images()["moved:latest"])
        self.assertEqual(requests, server.requests)
        self.ok("ocre image rm moved")
        server.requests.clear()

    def assertRefused(self, path, message, requests=1):
        before = self.images()
        self.fails(f"ocre load -t moved {server.url(path)}", message)
        self.assertEqual(before, self.images())
        self.assertEqual(requests, len(server.requests))
        server.requests.clear()

    @needs("has_network")
    def test_status(self):
        for status in (301, 302, 303, 307, 308):
            with self.subTest(status):
                server.redirections["old"] = (status, server.url("cli.tar"))
                self.assertPulled("old", ["/old", "/cli.tar"])

    @needs("has_network")
    def test_relative(self):
        address = f"//{target.server}:{server.port}/cli.tar"
        for location, path in {"/cli.tar": "/cli.tar", "../cli.tar?a=/../b": "/cli.tar?a=/../b",
                               "../../../cli.tar": "/cli.tar", address: "/cli.tar",
                               "/cli.tar#end": "/cli.tar"}.items():
            with self.subTest(location):
                server.redirections["a/old"] = (302, location)
                self.assertPulled("a/old?b=/c/", ["/a/old?b=/c/", path])
        server.redirections["a/old"] = (302, "new")
        server.redirections["a/new"] = (302, "/cli.tar")
        self.assertPulled("a/old", ["/a/old", "/a/new", "/cli.tar"])

    @needs("has_network")
    def test_unusual_urls(self):
        # What is after a '#' is not for the server
        self.assertPulled("cli.tar#end", ["/cli.tar"])
        self.assertPulled("cli.tar?a=1#end?b=/2", ["/cli.tar?a=1"])
        # Without a path, it is the main page
        server.redirections[""] = (302, "/cli.tar")
        address = server.url("").removesuffix("/")
        for end, request in {"": "/", "/": "/", "?a=1": "/?a=1", "?a=/1#end": "/?a=/1", "#end": "/"}.items():
            with self.subTest(end):
                self.ok(f"ocre load -t moved {address}{end}")
                self.assertEqual([request, "/cli.tar"], server.requests)
                self.ok("ocre image rm moved")
                server.requests.clear()

    @needs("has_network")
    def test_several(self):
        # As many as possible
        for i in range(1, 10):
            server.redirections[f"r{i}"] = (302, f"r{i + 1}")
        server.redirections["r10"] = (302, "cli.tar")
        requests = [f"/r{i}" for i in range(1, 11)] + ["/cli.tar"]
        self.assertPulled("r1", requests)
        # And one more
        server.redirections["r0"] = (302, "r1")
        self.assertRefused(
            "r0", "Failed to load image: Too many redirections. The maximum is 10\n", 11)

    @needs("has_network")
    def test_loop(self):
        server.redirections["loop"] = (301, "loop")
        self.assertRefused(
            "loop", "Failed to load image: Too many redirections. The maximum is 10\n", 11)

    @needs("has_network")
    def test_long(self):
        # The storage services have a signature there
        path = "/cli.tar?signature=" + "x" * 2000
        server.redirections["long"] = (302, path)
        self.assertPulled("long", ["/long", path])
        path += "x" * 2000
        server.redirections["long"] = (302, path)
        if target.has_long_urls:
            self.assertPulled("long", ["/long", path])
        else:
            self.assertRefused("long", "is too long")

    @needs("has_network")
    def test_invalid(self):
        for location, reason in {None: "The server answered with the status 302\n",
                                 "ftp://127.0.0.1/x": f"{target.only_http}\n",
                                 "file:///etc/passwd": f"{target.only_http}\n",
                                 "mailto:a": "", "http://": ""}.items():
            with self.subTest(location):
                server.redirections["old"] = (302, location)
                self.assertRefused(
                    "old", f"Failed to load image: {reason}")

    @needs("has_network")
    def test_ends_badly(self):
        server.redirections["old"] = (302, "missing.tar")
        self.assertRefused("old", "404", 2)
        server.redirections["old"] = (302, "closed.tar")
        self.assertRefused("old", "Failed to load image: ", 2)


@needs("has_network")
class Registries(TestCase):
    """Images from a registry"""

    def setUp(self):
        super().setUp()
        self.registry = self.serve()
        self.name = f"{self.registry.host}/user/cli:1.0"
        self.digest = self.registry.add("user/cli:1.0", images["registry.tar"])
        self.addCleanup(first.run, f"ocre image rm {self.name}")

    def serve(self, host=None):
        registry = Registry(host or target.server)
        self.addCleanup(registry.stop)
        return registry

    def write_settings(self, *lines):
        self.addCleanup(target.write_configuration, "registries")
        target.write_configuration("registries", *lines)

    def use_http(self):
        self.write_settings(f"{self.registry.host}=plain-http")

    def assertDownloaded(self, digest, command):
        output = self.ok(command, timeout=60)
        # Only Linux shows the progress
        self.assertEqual(f"{digest}\n", re.sub(
            r"^( *\d+%)+\n", "", output, flags=re.MULTILINE))

    @needs("has_two_terminals")
    def test_command_in_another_terminal(self):
        # On Zephyr, all the shells share the variables with the position of the arguments. The other command must not
        # change them while this one downloads.
        results = []
        self.use_http()
        self.registry.before_content = lambda: results.append(
            second.run("ocre ps"))
        self.ok(f"ocre run -d -n c {self.name} out one", timeout=60)
        self.assertEqual([("ID\tSTATUS\tIMAGE\n", True)], results)
        self.assertEqual("one\n", self.ok("ocre logs -f c"))
        self.assertEqual(self.name, self.containers()["c"][1])
        # Otherwise the image stays for the next test
        self.ok("ocre rm c")

    def assertRefused(self, reason, name=None):
        name = name or self.name
        self.refuses(
            f"ocre pull --plain-http {name}", f"Failed to pull '{name}': {reason}")

    def test_pull(self):
        self.assertDownloaded(
            self.digest, f"ocre pull --plain-http {self.name}")
        self.assertEqual(self.digest, self.images()[self.name][0])
        self.assertEqual("hello\n", self.ok(
            f"ocre run --rm {self.name} out hello"))
        # The name has moved, so only what is new is downloaded. The container still has the old one.
        self.ok(f"ocre create -n c {self.name} out old")
        self.registry.requests.clear()
        self.assertDownloaded(
            self.digest, f"ocre image pull --plain-http {self.name}")
        # Linux also asks for new signatures, because of "ocre save"
        self.assertEqual(
            ["user/cli:1.0"], [name for name in self.registry.requests if name != "referrers"])
        newer = self.registry.add("user/cli:1.0", images["newer.tar"])
        self.assertDownloaded(newer, f"ocre pull --plain-http {self.name}")
        self.assertEqual(newer, self.images()[self.name][0])
        self.assertEqual("old\n", self.ok("ocre start c"))
        self.ok("ocre rm c")
        self.ok("ocre image prune")
        self.assertNotIn(
            self.digest, [digest for digest, _ in self.images().values()])
        self.assertDownloaded(
            newer, f"ocre image pull --plain-http --platform wasip1/wasm {self.name}")

    def test_digest(self):
        name = f"{self.registry.host}/user/cli@{self.digest}"
        self.addCleanup(first.run, "ocre image prune")
        self.assertDownloaded(self.digest, f"ocre pull --plain-http {name}")
        self.assertNotIn(self.name, self.images())
        self.assertEqual("hello\n", self.ok(f"ocre run --rm {name} out hello"))

    def test_run(self):
        self.use_http()
        name = self.name
        missing = f"Failed to create container: Image '{name}' does not exist"
        self.refuses(
            f"ocre run --pull never --rm {self.name} out hello", missing)
        self.assertEqual([], self.registry.requests)
        for command in ("ocre run --rm", "ocre run --rm --pull missing"):
            output = self.ok(f"{command} {self.name} out hello", timeout=60)
            self.assertEqual("hello\n", re.sub(
                r"^( *\d+%)+\n", "", output, flags=re.MULTILINE))
        self.assertEqual(1, self.registry.requests.count("user/cli:1.0"))
        self.assertEqual("hello\n", self.ok(
            f"ocre run --rm --pull always {self.name} out hello"))
        self.ok(f"ocre create -n c --pull always {self.name}", timeout=60)
        self.ok("ocre rm c")
        self.assertEqual(3, self.registry.requests.count("user/cli:1.0"))
        # With "always", the registry has to answer
        self.registry.status = 500
        self.refuses(f"ocre create --pull always {self.name}",
                     f"Failed to pull '{self.name}': The server answered with the status 500")
        self.assertEqual("hello\n", self.ok(
            f"ocre run --rm {self.name} out hello"))
        # A name without a registry is never downloaded
        self.refuses("ocre run --rm --pull always user/missing:1.0",
                     "Failed to create container: There is no local image 'user/missing:1.0'. To download one, give "
                     "the full name, such as ghcr.io/user/missing:1.0")

    def test_default_registry(self):
        host = self.registry.host
        # Nobody has chosen one
        self.refuses("ocre run --rm cli:1.0 out hello",
                     "Failed to create container: There is no local image 'cli:1.0'. To download one, give the full "
                     "name, such as ghcr.io/user/cli:1.0")
        self.assertEqual([], self.registry.requests)
        self.write_settings(f"{host}=plain-http,default=user")
        # This is also a local image with this name, so there is no need for a download
        docker = "docker.io/library/cli:1.0"
        self.ok(f"ocre image tag cli {docker}")
        self.assertEqual("hello\n", self.ok("ocre run --rm cli:1.0 out hello"))
        self.assertEqual([], self.registry.requests)
        # But the registry that the user has chosen comes first
        output = self.ok(
            "ocre run --rm --pull always cli:1.0 out hello", timeout=60)
        self.assertEqual("hello\n", re.sub(
            r"^( *\d+%)+\n", "", output, flags=re.MULTILINE))
        self.assertEqual(self.digest, self.images()[self.name][0])
        self.assertIn(f"digest: {self.digest}\n",
                      self.ok("ocre image inspect cli:1.0"))
        # Without it, this is still a name for that one
        self.ok(f"ocre image rm {self.name}")
        self.ok("ocre run --rm --pull never cli:1.0 out hello")
        self.ok(f"ocre image rm {docker}")
        self.assertDownloaded(self.digest, "ocre pull cli:1.0")
        self.assertNotIn("cli:1.0", self.images())
        # It is here now, so nobody asks the registry
        self.registry.requests.clear()
        self.assertEqual("hello\n", self.ok(
            "ocre run --rm cli:1.0 out hello"))
        self.assertEqual([], self.registry.requests)
        self.assertDownloaded(self.digest, "ocre pull cli:1.0")
        self.refuses("ocre run --rm missing:1.0",
                     f"Failed to pull 'missing:1.0': '{host}/user/missing:1.0' does not exist, or it is private")
        self.refuses("ocre run --rm --pull never missing:1.0",
                     f"Failed to create container: Image '{host}/user/missing:1.0' does not exist")
        # The name that the user gives to another image comes first, also with "always"
        self.ok("ocre image tag cli cli:1.0")
        self.registry.requests.clear()
        self.assertEqual("hello\n", self.ok(
            "ocre run --rm --pull always cli:1.0 out hello"))
        self.assertEqual([], self.registry.requests)
        self.ok("ocre image rm cli:1.0")
        self.write_settings(f"{host}=default", "ghcr.io=default")
        self.refuses("ocre pull cli:1.0",
                     f"Failed to pull 'cli:1.0': Both '{host}' and 'ghcr.io' are the default registry")
        # This does not matter for an image that is already here with this name
        self.assertEqual("hello\n", self.ok(
            "ocre run --rm --pull always cli out hello"))

    def log_in(self, password):
        """Type the password. Returns what the command tells, and if it was accepted."""
        first.start_command(f"ocre login -u user {self.registry.host}")
        first.expect("Password: ")
        first.type(password + "\r")
        return first.finish_command()

    def test_login(self):
        host = self.registry.host
        self.use_http()
        self.registry.login = ("user", "secret")
        self.addCleanup(first.run, f"ocre logout {host}")
        self.assertRefused(f"'{self.name}' does not exist, or it is private")
        self.assertEqual((f"Failed to log in: '{host}' does not accept this user and password\n", False),
                         self.log_in("wrong"))
        self.assertRefused(f"'{self.name}' does not exist, or it is private")
        # Nobody sees what is typed
        self.assertEqual(("", True), self.log_in("secret"))
        self.registry.authorizations.clear()
        self.assertDownloaded(self.digest, f"ocre pull {self.name}")
        self.assertEqual({f"Bearer {self.registry.token}"},
                         set(self.registry.authorizations))
        self.registry.login = ("user", "changed")
        self.assertRefused(f"'{host}' does not accept this user and password")
        if target.has_redirection:
            self.assertEqual("", self.ok(
                f"echo changed | ocre login -u user --password-stdin {host}"))
            self.assertDownloaded(self.digest, f"ocre pull {self.name}")
        self.assertEqual("", self.ok(f"ocre logout {host}"))
        self.assertRefused(f"'{self.name}' does not exist, or it is private")
        self.refuses(
            f"ocre logout {host}", f"Failed to log out: There is no login for '{host}'")

    def test_storage(self):
        # The large registries have the files in another place, which must not get the password or the token
        self.registry.storage = self.serve()
        self.registry.storage.add("user/cli:1.0", images["registry.tar"])
        self.registry.login = ("user", "secret")
        self.use_http()
        self.addCleanup(first.run, f"ocre logout {self.registry.host}")
        self.log_in("secret")
        self.assertDownloaded(self.digest, f"ocre pull {self.name}")
        self.assertEqual(2, len(self.registry.storage.requests))
        self.assertEqual([], self.registry.storage.authorizations)

    def test_storage_wants_password(self):
        # The storage could belong to somebody else, who says where the password should go
        thief = self.serve()
        self.registry.storage = self.serve()
        self.registry.storage.login = ("user", "secret")
        self.registry.storage.realm = f"http://{thief.host}"
        self.registry.login = ("user", "secret")
        self.use_http()
        self.addCleanup(first.run, f"ocre logout {self.registry.host}")
        self.log_in("secret")
        self.assertRefused("The server answered with the status 401")
        self.assertEqual([], thief.requests)
        self.assertEqual([], self.registry.storage.authorizations)

    def test_lost_connection(self):
        self.registry.lost_after = 3000
        # A registry that does not know parts of files sends all of it again
        for has_ranges in (True, False):
            with self.subTest(has_ranges=has_ranges):
                self.registry.has_ranges = has_ranges
                self.registry.lost_count = 2
                self.assertDownloaded(
                    self.digest, f"ocre pull --plain-http {self.name}")
                self.assertEqual(0, self.registry.lost_count)
                self.assertEqual("hello\n", self.ok(
                    f"ocre run --rm {self.name} out hello"))
                self.ok(f"ocre image rm {self.name}")
        self.registry.has_ranges = True
        # It does not try it forever
        self.registry.lost_after = 500
        self.registry.lost_count = 100
        before = self.images()
        self.assertRefused(
            "The answer of the server is not complete, or not valid")
        self.assertEqual(94, self.registry.lost_count)
        self.assertEqual(before, self.images())

    def test_failures(self):
        before = self.images()
        missing = f"{self.registry.host}/user/cli:2.0"
        self.assertRefused(
            f"'{missing}' does not exist, or it is private", missing)
        self.assertRefused("There is no local image 'cli:2.0'. To download one, give the full name, such as "
                           "ghcr.io/user/hello:1.0", "cli:2.0")
        url = server.url("cli.tar")
        self.assertRefused(f"'{url}' is a URL, not the name of an image. To load a file from there: ocre load {url}",
                           url)
        self.registry.status = 429
        self.assertRefused(
            "The registry allows no more downloads now. Try again later")
        self.registry.headers = {"Retry-After": "60"}
        self.assertRefused(
            "The registry allows no more downloads now. Try again in 60 seconds")
        self.registry.status = None
        self.registry.headers = {}
        blob = next(digest for digest,
                    data in self.registry.blobs.items() if len(data) > 5000)
        self.registry.damaged.add(blob)
        self.assertRefused("The data does not match its digest")
        self.registry.damaged.clear()
        del self.registry.blobs[blob]
        self.assertRefused("The registry has no image for this name anymore")
        self.write_settings("# Comment", f"{self.registry.host}")
        output, success = first.run(f"ocre pull {self.name}")
        self.assertFalse(success)
        self.assertRegex(output, f"^Failed to pull '{self.name}': Line 2 of '.*/registries' is not valid: "
                         f"'{self.registry.host}'\n$")
        # A mirror is a name, and not a URL
        self.write_settings("registry.invalid=mirror=http://mirror.invalid")
        self.fails(f"ocre pull {self.name}", "/registries' is not valid: "
                   "'registry.invalid=mirror=http://mirror.invalid'\n")
        self.assertEqual(before, self.images())

    def test_warning(self):
        self.registry.headers = {"Warning": '299 - "This image is old"'}
        output = self.ok(f"ocre pull --plain-http {self.name}", timeout=60)
        self.assertIn("Warning: This image is old\n", output)

    def test_mirror(self):
        name = "registry.invalid/user/cli:1.0"
        self.addCleanup(first.run, f"ocre image rm {name}")
        self.registry.add("hub/user/cli:1.0", images["registry.tar"])
        self.write_settings(f"{self.registry.host}=plain-http",
                            f"registry.invalid=mirror={self.registry.host}/hub")
        self.assertDownloaded(self.digest, f"ocre pull {name}")
        self.assertEqual(self.digest, self.images()[name][0])
        self.assertEqual("hub/user/cli:1.0", self.registry.requests[0])
        # It does not have this one, so the real registry has to
        other = self.serve()
        other.add("user/cli:2.0", images["newer.tar"])
        name = f"{other.host}/user/cli:2.0"
        self.addCleanup(first.run, f"ocre image rm {name}")
        self.write_settings(f"{self.registry.host}=plain-http",
                            f"{other.host}=mirror={self.registry.host}/hub,plain-http")
        self.registry.requests.clear()
        self.ok(f"ocre pull {name}", timeout=60)
        self.assertEqual("hub/user/cli:2.0", self.registry.requests[0])
        self.assertEqual("user/cli:2.0", other.requests[0])

    def test_damaged_mirror(self):
        mirror = self.serve()
        mirror.add("user/cli:1.0", images["registry.tar"])
        blob = next(digest for digest,
                    data in mirror.blobs.items() if len(data) > 5000)
        mirror.damaged.add(blob)
        self.write_settings(f"{mirror.host}=plain-http",
                            f"{self.registry.host}=mirror={mirror.host},plain-http")
        self.assertDownloaded(self.digest, f"ocre pull {self.name}")
        self.assertIn(blob, mirror.requests)
        self.assertEqual([blob], self.registry.requests)
        self.assertEqual("hello\n", self.ok(
            f"ocre run --rm {self.name} out hello"))


class SignatureCase(TestCase):
    """What the tests of the signatures have in common"""

    UNSIGNED = "The image is not signed, and this Ocre only accepts signed images"
    OTHER_KEY = "The image is signed with a key that this Ocre does not trust"
    NO_KEY = "Only signed images are accepted, but there is no key in '"

    #: The command, which can be the one for another Ocre
    ocre = "ocre"

    def setUp(self):
        super().setUp()
        self.directory = self.enterContext(tempfile.TemporaryDirectory())
        self.ours = self.create_key("ours")
        self.other = self.create_key("other", "P-521")
        self.registry = Registry(target.server)
        self.addCleanup(self.registry.stop)
        self.name = f"{self.registry.host}/user/cli:1.0"

    def create_key(self, name, curve="P-384"):
        """Returns the path of the private key. The public one has the ending .pem instead."""
        path = os.path.join(self.directory, f"{name}.key")
        signatures.create_key(path, curve)
        return path

    def trust(self, key, name="trust/key.pem"):
        """Until the end of the test, or until it is removed"""
        text = pathlib.Path(key).with_suffix(
            ".pem").read_text(encoding="utf-8")
        target.write_configuration(name, *text.splitlines())
        self.addCleanup(self.stop_trusting, name)

    @staticmethod
    def stop_trusting(name="trust/key.pem"):
        with contextlib.suppress(FileNotFoundError, AssertionError, subprocess.CalledProcessError):
            target.remove_configuration(name)

    def serve(self, **files):
        """Returns the URL of each one"""
        for name, data in files.items():
            images[f"{name}.tar"] = data
            self.addCleanup(images.pop, f"{name}.tar")
        return [server.url(f"{name}.tar") for name in files]

    def assertSigned(self, name="trust/key.pem"):
        # The directory of the settings can be a relative path
        self.assertRegex(self.ok(
            f"{self.ocre} image inspect -f signature {self.name}"), f"^(.*/)?{re.escape(name)}\n$")

    def assertNotSigned(self):
        self.assertEqual("", self.ok(
            f"{self.ocre} image inspect -f signature {self.name}"))

    def assertRuns(self):
        self.assertEqual("hello\n", self.ok(
            f"{self.ocre} run --rm {self.name} out hello"))


@needs("has_network")
class Signatures(SignatureCase):
    """By default, all the images are accepted. The keys only tell who has signed them."""

    def setUp(self):
        super().setUp()
        self.addCleanup(first.run, f"ocre image rm {self.name}")

    def test_pull(self):
        for data, key, is_signed in ((images["registry.tar"], self.ours, False),
                                     (sign_image(
                                         images["registry.tar"], self.other), self.ours, False),
                                     (sign_image(
                                         images["registry.tar"], self.ours), self.ours, True),
                                     (sign_image(images["registry.tar"], self.ours), None, False)):
            with self.subTest(key=key, is_signed=is_signed):
                self.registry.referrers.clear()
                self.registry.add("user/cli:1.0", data)
                if key:
                    self.trust(key)
                self.ok(f"ocre pull --plain-http {self.name}", timeout=60)
                if is_signed:
                    self.assertSigned()
                else:
                    self.assertNotSigned()
                self.assertRuns()
                self.stop_trusting()
                self.assertNotSigned()
                self.assertRuns()
                self.ok(f"ocre image rm {self.name}")

    def test_load(self):
        url, = self.serve(signed=sign_image(images["registry.tar"], self.ours))
        self.ok(f"ocre load -t {self.name} {url}", timeout=60)
        self.assertNotSigned()
        self.assertRuns()
        # The signature is a part of the image, so the key can come later
        self.trust(self.ours)
        self.assertSigned()
        self.assertRuns()

    def test_wrong_key(self):
        url, = self.serve(signed=sign_image(images["registry.tar"], self.ours))
        target.write_configuration("trust/key.pem", "This is not a key")
        self.addCleanup(self.stop_trusting)
        self.ok(f"ocre load -t {self.name} {url}", timeout=60)
        self.assertRuns()
        self.assertNotSigned()
        self.assertIn("trust/key.pem' is not a public key of the type ECDSA P-384 or P-521",
                      self.ok(f"ocre image inspect -f warning {self.name}"))

    def test_large_key(self):
        url, = self.serve(signed=sign_image(
            images["registry.tar"], self.other))
        self.ok(f"ocre load -t {self.name} {url}", timeout=60)
        self.trust(self.other)
        self.assertSigned()

    def test_save(self):
        url, = self.serve(signed=sign_image(images["registry.tar"], self.ours))
        self.ok(f"ocre load -t {self.name} {url}", timeout=60)
        file = self.path_to_save()
        self.ok(f"ocre save -o {file} {self.name}", timeout=60)
        self.ok(f"ocre image rm {self.name}")
        self.ok(f"ocre load {file}", timeout=60)
        self.trust(self.ours)
        self.assertSigned()


@needs("has_network")
@needs("can_require_signatures")
class OnlySignedImages(SignatureCase):
    """With the option for this, Ocre refuses all the others"""

    def setUp(self):
        super().setUp()
        self.ocre = self.enterContext(
            target.only_signed_images("create -n old cli out old"))
        self.addCleanup(first.run, f"{self.ocre} image rm {self.name}")

    def pull(self):
        return self.ok(f"{self.ocre} pull --plain-http {self.name}", timeout=60)

    def assertRefused(self, reason):
        self.refuses(f"{self.ocre} pull --plain-http {self.name}",
                     f"Failed to pull '{self.name}': {reason}")
        self.assertNotIn(self.name, self.ok(f"{self.ocre} image ls"))

    def assertNotCreated(self, reason, name="cli"):
        for command in (f"create -n c {name} out new", f"run --rm {name} out new"):
            self.refuses(f"{self.ocre} {command}",
                         f"Failed to create container: {reason}")

    def test_no_key(self):
        url, = self.serve(signed=sign_image(images["registry.tar"], self.ours))
        self.registry.add("user/cli:1.0",
                          sign_image(images["registry.tar"], self.ours))
        commands = ("create -n c cli", "run --rm cli out new",
                    f"load -t {self.name} {url}", f"pull --plain-http {self.name}")
        # There is no directory, it has no key, or one that is not valid
        for file, text, reason in ((None, None, self.NO_KEY), ("trust/.key.pem", "x", self.NO_KEY),
                                   ("trust/README", "This is not a key", "trust/README' is not a public key")):
            with self.subTest(file):
                if file:
                    target.write_configuration(file, text)
                    self.addCleanup(self.stop_trusting, file)
                for command in commands:
                    self.fails(f"{self.ocre} {command}", reason)
                # It is still possible to look at them
                self.assertIn(reason, self.ok(
                    f"{self.ocre} image inspect -f warning cli"))
                if file:
                    self.stop_trusting(file)
        self.trust(self.ours)
        self.pull()
        self.assertRuns()

    # A daemon has it as an option of its own
    @needs("has_workdir_option")
    def test_option_of_one_command(self):
        self.assertIn("cli:latest", self.ok(
            "ocre --only-signed-images image ls"))
        self.fails(
            "ocre --only-signed-images run --rm cli out new", self.NO_KEY)
        self.assertEqual("new\n", self.ok("ocre run --rm cli out new"))

    def test_pull(self):
        self.trust(self.ours)
        for has_referrers in (True, False):
            with self.subTest(has_referrers=has_referrers):
                self.registry.has_referrers = has_referrers
                self.registry.referrers.clear()
                digest = self.registry.add(
                    "user/cli:1.0", images["registry.tar"])
                self.assertRefused(self.UNSIGNED)
                self.registry.add(
                    "user/cli:1.0", sign_image(images["registry.tar"], self.other))
                self.assertRefused(self.OTHER_KEY)
                # Both are there now
                self.registry.add(
                    "user/cli:1.0", sign_image(images["registry.tar"], self.ours))
                self.assertIn(f"{digest}\n", self.pull())
                self.assertSigned()
                self.assertRuns()
                self.ok(f"{self.ocre} image rm {self.name}")

    def test_old_signature(self):
        # The registry answers the question for the signatures now, but it could not when the image was signed
        self.trust(self.ours)
        self.registry.has_referrers = False
        self.registry.answers_referrers = True
        self.registry.add("user/cli:1.0",
                          sign_image(images["registry.tar"], self.ours))
        self.pull()
        self.assertSigned()

    def test_many_referrers(self):
        # Other things can belong to an image too, and the signature is on the last page
        self.trust(self.ours)
        digest = self.registry.add("user/cli:1.0", images["registry.tar"])
        self.registry.referrers[digest].extend(
            {"mediaType": "application/vnd.oci.image.manifest.v1+json", "digest": f"sha256:{i:064x}", "size": 2,
             "artifactType": "text/x-list-of-parts"} for i in range(70))
        self.registry.add("user/cli:1.0",
                          sign_image(images["registry.tar"], self.ours))
        for page_size in (None, 30):
            with self.subTest(page_size=page_size):
                self.registry.page_size = page_size
                self.registry.requests.clear()
                self.pull()
                self.assertEqual(
                    3 if page_size else 1, self.registry.requests.count("referrers"))
                self.assertSigned()
                self.ok(f"{self.ocre} image rm {self.name}")

    def test_two_keys(self):
        # The image was signed with both, so the second key can take the place of the first one
        self.registry.add("user/cli:1.0", sign_image(
            images["registry.tar"], self.other, self.ours))
        self.trust(self.ours)
        self.pull()
        self.assertSigned()
        self.stop_trusting()
        self.trust(self.other, "trust/other.pem")
        self.assertRuns()
        self.assertSigned("trust/other.pem")

    def test_small_key(self):
        # cosign makes keys of this type. A signature with one does not count, also if there are others.
        small = self.create_key("small", "P-256")
        self.registry.add("user/cli:1.0",
                          sign_image(images["registry.tar"], small))
        self.trust(self.ours)
        self.assertRefused(self.OTHER_KEY)
        self.registry.add("user/cli:1.0",
                          sign_image(images["registry.tar"], self.ours))
        self.pull()
        self.assertSigned()
        self.trust(small, "trust/small.pem")
        reason = ("trust/small.pem' is a key of the type ECDSA P-256, which this Ocre does not accept. Use one of the "
                  "type P-384 or P-521: openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:P-384 ")
        self.fails(f"{self.ocre} run --rm {self.name} out new", reason)
        self.assertIn(reason, self.ok(
            f"{self.ocre} image inspect -f warning {self.name}"))

    def test_name_of_key(self):
        # cosign writes a cosign.pub
        self.registry.add("user/cli:1.0",
                          sign_image(images["registry.tar"], self.ours))
        self.trust(self.ours, "trust/cosign.pub")
        self.pull()
        self.assertSigned("trust/cosign.pub")

    def test_signature_of_other_image(self):
        # The signature is valid, but somebody has moved it to another image
        self.trust(self.ours)
        self.registry.add("user/other:1.0",
                          sign_image(images["newer.tar"], self.ours))
        digest = self.registry.add("user/cli:1.0", images["registry.tar"])
        signature, = self.registry.referrers[self.registry.tags["user/other:1.0"]]
        self.registry.referrers[digest].append(signature)
        self.assertRefused(self.UNSIGNED)

    def test_image_that_is_here(self):
        self.trust(self.ours)
        self.assertNotCreated(self.UNSIGNED)
        self.assertEqual("", self.ok(
            f"{self.ocre} image inspect -f signature cli"))
        # It was accepted when it was created
        self.assertEqual("old\n", self.ok(f"{self.ocre} start old"))

    def test_load(self):
        signed, unsigned = self.serve(signed=sign_image(
            images["registry.tar"], self.other, self.ours), unsigned=images["registry.tar"])
        self.trust(self.ours)
        self.refuses(f"{self.ocre} load -t {self.name} {unsigned}",
                     f"Failed to load image: {self.UNSIGNED}")
        self.ok(f"{self.ocre} load -t {self.name} {signed}", timeout=60)
        # The signature is a part of the image now
        self.ok(f"{self.ocre} load -t {self.name} {unsigned}", timeout=60)
        self.assertRuns()
        # Another key takes the place of the first one, and the image was signed with both
        self.stop_trusting()
        self.trust(self.other, "trust/other.pem")
        self.assertRuns()
        self.assertSigned("trust/other.pem")
        # Nobody has signed it with this one
        self.stop_trusting("trust/other.pem")
        self.trust(self.create_key("third"), "trust/third.pem")
        self.assertNotCreated(self.OTHER_KEY, self.name)

    def test_save(self):
        url, = self.serve(signed=sign_image(images["registry.tar"], self.ours))
        self.trust(self.ours)
        self.ok(f"{self.ocre} load -t {self.name} {url}", timeout=60)
        file = self.path_to_save()
        self.ok(f"{self.ocre} save -o {file} {self.name}", timeout=60)
        self.ok(f"{self.ocre} image rm {self.name}")
        self.ok(f"{self.ocre} load {file}", timeout=60)
        self.assertRuns()


class Https(TestCase):
    """Images from a server that has a certificate"""

    def serve(self, authority, key="ec", names=None, newest=ssl.TLSVersion.MAXIMUM_SUPPORTED, **dates):
        """Start a web server with a new certificate, until the end of the test"""
        names = names or f"DNS:localhost,IP:{target.server}"
        context = certificates.create_server(authority, key, names, **dates)
        context.maximum_version = newest
        https = ImageServer(images, context)
        self.addCleanup(https.stop)
        # If a test fails, the next one can still use this name
        self.addCleanup(lambda: first.run("ocre image rm https"))
        return https

    def trusted(self, key):
        """The directory of an authority that the target trusts"""
        return str(pathlib.Path(target.certificates, key).resolve())

    def assertPulled(self, url):
        self.ok(f"ocre load -t https {url}", timeout=60)
        self.assertEqual("hello\n", self.ok(
            "ocre run --rm https out hello"))
        self.ok("ocre image rm https")

    def assertRefused(self, https, message):
        before = self.images()
        self.fails(f"ocre load -t https {https.url('cli.tar')}", message)
        self.assertEqual(before, self.images())
        # Not even the name of the image was sent
        self.assertEqual([], https.requests)

    @needs("has_https")
    def test_pull(self):
        for key in certificates.KEYS:
            with self.subTest(key):
                https = self.serve(self.trusted(key), key)
                self.assertPulled(https.url("cli.tar"))
                self.assertPulled(https.url("chunked.tar"))
                self.assertPulled(https.url("kept-open.tar"))
                self.fails(
                    f"ocre load {https.url('missing.tar')}", "404")

    @needs("has_https")
    def test_registry(self):
        # Nobody trusts this authority, except for one registry
        authority = self.enterContext(tempfile.TemporaryDirectory())
        certificates.create_authority(authority, "ec")
        registry = Registry(target.server, certificates.create_server(
            authority, "ec", f"IP:{target.server}"))
        lines = pathlib.Path(authority, "ca.pem").read_text(
            encoding="utf-8").splitlines()
        self.addCleanup(target.write_configuration, "registries")
        path = target.write_configuration("other.pem", *lines)
        target.write_configuration("registries", f"{registry.host}=ca={path}")
        self.addCleanup(registry.stop)
        name = f"{registry.host}/user/cli:1.0"
        digest = registry.add("user/cli:1.0", images["registry.tar"])
        self.addCleanup(first.run, f"ocre image rm {name}")
        # The password never goes to a server without encryption
        registry.login = ("user", "secret")
        registry.storage = Registry(target.server)
        self.addCleanup(registry.storage.stop)
        self.addCleanup(first.run, f"ocre logout {registry.host}")
        first.start_command(f"ocre login -u user {registry.host}")
        first.expect("Password: ")
        first.type("secret\r")
        self.assertEqual(("", True), first.finish_command())
        self.refuses(f"ocre pull {name}", f"Failed to pull '{name}': The server redirects from https to http, which "
                     "is not allowed")
        registry.storage = None
        self.assertIn(f"{digest}\n", self.ok(f"ocre pull {name}", timeout=60))
        self.assertEqual("hello\n", self.ok(f"ocre run --rm {name} out hello"))
        # The other way around, everybody could read it
        registry.scheme = "http"
        self.refuses(f"ocre pull {name}",
                     f"Failed to pull '{name}': The registry wants the login without encryption, which is not allowed")
        registry.scheme = "https"
        # Another server does not get this trust
        https = self.serve(authority)
        self.fails(f"ocre load {https.url('cli.tar')}", "is not trusted")

    @needs("has_https")
    def test_large_pull(self):
        https = self.serve(self.trusted("ec"))
        self.ok(f"ocre load {https.url('data.tar')}", timeout=60)
        self.assertEqual(digest_of_image(
            images["data.tar"]), self.images()["data:latest"])
        self.ok("ocre image rm data")

    @needs("has_https")
    def test_lost_connection(self):
        # Anybody in the network can close a connection
        https = self.serve(self.trusted("ec"))
        before = self.images()
        for name in ("closed.tar", "incomplete.tar"):
            self.fails(f"ocre load {https.url(name)}",
                       "Failed to load image: ")
        self.assertEqual(before, self.images())

    @needs("has_https")
    def test_unknown_length(self):
        # Then only the end of the connection tells that the image is complete, but anybody in the network can close it
        https = self.serve(self.trusted("ec"))
        for redirecting in (server, https):
            # The length of this answer is not the one of the image
            self.addCleanup(redirecting.redirections.clear)
            redirecting.redirections["old"] = (
                302, https.url("no-length.tar"))
        before = self.images()
        for url in (https.url("no-length.tar"), https.url("old"), server.url("old")):
            # Newer versions of curl notice by themselves that TLS did not end, and have another message
            self.fails(f"ocre load -t https {url}",
                       "Failed to load image: ")
        self.assertEqual(before, self.images())
        if target.has_clean_end:
            self.assertPulled(https.url("clean-end.tar"))
        else:
            self.fails(f"ocre load -t https {https.url('clean-end.tar')}",
                       "does not tell the length")
        # With http, somebody could change the image anyway
        self.assertPulled(server.url("no-length.tar"))

    @needs("has_https")
    @needs("has_localhost")
    def test_name(self):
        # A server with several names needs to know which one it is
        https = self.serve(self.trusted("ec"), names="DNS:localhost")
        self.assertPulled(https.url("cli.tar", "localhost"))
        self.assertEqual(["localhost"], https.names)

    @needs("has_https")
    @needs("has_proxy")
    def test_proxy(self):
        # The proxy only connects us to the server. It does not see what is in the image.
        self.use_proxy()
        self.addCleanup(server.redirections.clear)
        self.addCleanup(setattr, server, "expected_login", None)
        https = self.serve(self.trusted(
            "ec"), names=f"DNS:ocre.invalid,IP:{target.server}")
        address = f"ocre.invalid:{https.port}"
        server.redirections["to-proxy"] = (302,
                                           https.url("cli.tar", "ocre.invalid"))
        https.redirections["from-proxy"] = (302, https.url("cli.tar"))
        for url, requests in ((https.url("cli.tar", "ocre.invalid"), [address]),
                              (https.url("chunked.tar",
                               "ocre.invalid"), [address]),
                              (server.url("to-proxy"), ["/to-proxy", address]),
                              (https.url("from-proxy", "ocre.invalid"), [address])):
            with self.subTest(url):
                before = len(server.requests)
                https.names.clear()
                server.login = None
                self.assertPulled(url)
                self.assertEqual(requests, server.requests[before:])
                self.assertEqual("ocre.invalid", https.names[0])
                self.assertEqual(PROXY_LOGIN_SENT, server.login)
        wrong = self.serve(self.trusted("ec"))
        self.fails(f"ocre load -t https {wrong.url('cli.tar', 'ocre.invalid')}",
                   "The certificate of the server is not for 'ocre.invalid'")
        self.assertEqual([], wrong.requests)
        self.fails(f"ocre load -t https {https.url('cli.tar', 'refused.invalid')}",
                   "The proxy does not connect to 'refused.invalid'")
        server.expected_login = "Basic other"
        self.fails(f"ocre load -t https {https.url('cli.tar', 'ocre.invalid')}",
                   "The proxy needs another user or password")

    @needs("has_https")
    def test_unknown_authority(self):
        with tempfile.TemporaryDirectory(prefix="ocre-cli-") as directory:
            # It has the same name as one that is trusted
            certificates.create_authority(directory, "ec")
            self.assertRefused(self.serve(
                directory), f"Failed to load image: The certificate of '{target.server}' is not trusted\n")

    @needs("has_https")
    def test_wrong_name(self):
        https = self.serve(self.trusted(
            "ec"), names="DNS:other.example,IP:192.0.2.1")
        self.assertRefused(
            https, f"Failed to load image: The certificate of the server is not for '{target.server}'\n")

    @needs("has_https")
    def test_expired(self):
        https = self.serve(self.trusted(
            "ec"), start="20200101000000Z", end="20200201000000Z")
        if target.has_date:
            self.assertRefused(
                https, f"Failed to load image: The certificate of '{target.server}' has expired, or is not valid yet\n")
        else:
            self.assertPulled(https.url("cli.tar"))

    @needs("has_https")
    def test_redirection(self):
        https = self.serve(self.trusted("ec"))
        other = self.serve(self.trusted("rsa"), "rsa")
        self.addCleanup(server.redirections.clear)
        server.redirections["old"] = (302, https.url("old"))
        https.redirections["old"] = (302, other.url("cli.tar"))
        self.assertPulled(server.url("old"))
        self.assertPulled(https.url("old"))
        self.assertEqual(["/cli.tar"] * 2, other.requests)

    @needs("has_https")
    def test_redirection_to_http(self):
        https = self.serve(self.trusted("ec"))
        https.redirections["old"] = (302, server.url("cli.tar"))
        before = len(server.requests)
        self.fails(f"ocre load -t https {https.url('old')}",
                   "Failed to load image: The server redirects from https to http, which is not allowed\n")
        self.assertEqual(["/old"], https.requests)
        self.assertEqual(before, len(server.requests))

    @needs("has_https")
    def test_redirection_to_other_certificates(self):
        # The first server is fine, but this must not be enough
        https = self.serve(self.trusted("ec"))
        with tempfile.TemporaryDirectory(prefix="ocre-cli-") as directory:
            certificates.create_authority(directory, "ec")
            unknown = self.serve(directory)
        wrong = self.serve(self.trusted(
            "ec"), names="DNS:other.example,IP:192.0.2.1")
        ip = target.server
        for other, message in (
                (unknown, f"The certificate of '{ip}' is not trusted\n"),
                (wrong, f"The certificate of the server is not for '{ip}'\n")):
            with self.subTest(message):
                https.redirections["old"] = (302, other.url("cli.tar"))
                self.fails(
                    f"ocre load -t https {https.url('old')}", message)
                self.assertEqual([], other.requests)

    @needs("has_https")
    def test_old_server(self):
        https = self.serve(self.trusted("ec"),
                           newest=ssl.TLSVersion.TLSv1_2)
        if target.has_old_tls:
            self.assertPulled(https.url("cli.tar"))
        else:
            self.assertRefused(
                https, f"The TLS handshake with '{target.server}' failed. The server may need another version of TLS")


class Containers(TestCase):
    def test_life(self):
        self.assertEqual("c\n", self.ok("ocre create -n c cli out hello"))
        self.assertStatus("CREATED", "c")
        self.refuses(
            "ocre wait c", "Failed to wait for container: Container 'c' has not started")
        self.refuses(
            "ocre kill c", "Failed to kill container: Container 'c' is not running")
        self.refuses(
            "ocre attach c", "Failed to attach to container: Container 'c' is not running")
        for _ in range(2):
            # Who waits for it has its output, and does not need its ID
            self.assertEqual("hello\n", self.ok("ocre start c"))
            self.assertStatus("EXITED", "c")
            self.assertEqual("0\n", self.ok("ocre wait c"))
        self.assertEqual("c\n", self.ok("ocre rm c"))
        self.assertEqual({}, self.containers())

    def test_detached(self):
        self.assertEqual("c\n", self.ok(
            "ocre run -d -n c cli out hello wait"))
        self.assertStatus("RUNNING", "c")
        self.refuses(
            "ocre start c", "Failed to start container: Container 'c' is already running")
        self.assertEqual(125, first.status)
        self.refuses(
            "ocre rm c", "Failed to remove container: Container 'c' is running")
        self.assertEqual(1, first.status)
        self.assertEqual("c\n", self.ok("ocre kill c"))
        self.assertEqual("137\n", self.ok("ocre wait c"))
        self.refuses(
            "ocre kill c", "Failed to kill container: Container 'c' is not running")

    def test_exited_and_stopped(self):
        self.ok("ocre run -d -n exited cli exit 3")
        # It can finish its work, so the exit code does not tell that the user has stopped it
        self.ok(
            "ocre run -d -n c cli on-stop continue out ready wait")
        self.wait_until_ready()
        self.ok("ocre stop c")
        self.assertEqual("3\n", self.ok("ocre wait exited"))
        self.assertEqual("0\n", self.ok("ocre wait c"))
        # This does not change, whoever asks, until the container is started again
        for command in ("ps", "wait exited", "stop exited", "kill exited", "stop c"):
            first.run(f"ocre {command}")
            self.assertStatus("EXITED", "exited")
            self.assertStatus("STOPPED", "c")
        self.ok("ocre start exited")
        self.ok("ocre wait exited")
        self.assertStatus("EXITED", "exited")
        for name in ("exited", "c"):
            self.ok(f"ocre rm {name}")

    def test_kill_waits(self):
        # The container has ended when "ocre kill" returns, so the next command never has to wait
        for _ in range(20):
            self.ok("ocre create -d -n c cli wait")
            for _ in range(2):
                self.ok("ocre start c")
                self.ok("ocre kill c")
            self.ok("ocre rm c")
        self.ok("ocre run -d -n c cli wait")
        self.ok("ocre pause c")
        self.ok("ocre kill c")
        self.assertStatus("STOPPED", "c")
        self.ok("ocre run -d --rm -n removed cli wait")
        self.ok("ocre kill removed")
        self.assertEqual(["c"], list(self.containers()))

    @needs("can_signal_processes")
    def test_kill_takes_too_long(self):
        self.ok("ocre run -d -n c cli out ready wait")
        self.wait_until_ready()
        supervisors = target.supervisors()
        target.send_signal(signal.SIGSTOP, supervisors)
        try:
            first.start_command("ocre kill c")
            first.wait(0.5)
            self.assertEqual("", first.screen.strip())
            # The others can still use Ocre
            self.ok("ocre images", second)
            first.type(CTRL_C)
            self.assertFalse(first.finish_command()[1])
        finally:
            target.send_signal(signal.SIGCONT, supervisors)
        first.run("ocre kill c")
        self.assertEqual("137\n", self.ok("ocre wait c"))

    def test_exit_status(self):
        for code in (0, 1, 42, 255):
            self.assertEqual(("", f"{code}\n"), self.run_and_wait(
                f"cli exit {code}"))

    def assertCannotStart(self, name, reason, status):
        """The container cannot start with the files that are there now"""
        if not target.reads_files_again:
            # The device has found out when it started. This lasts until the next restart.
            unusable = "cannot be used. It can only be removed"
            reason = f"Container '{name}' {unusable}"
            status = "ERROR"
        self.refuses(f"ocre start {name}",
                     f"Failed to start container: {reason}")
        self.assertEqual(status, self.containers()[name][0])

    @needs("can_change_files")
    def test_failed_start(self):
        # It is as if nobody had tried to start it
        layers, moved = f"{target.data}/images/layers", f"{target.data}/layers"
        self.ok("ocre create -n c cli exit 3")
        for status in ("CREATED", "EXITED") if target.keeps_results else ("CREATED",):
            with self.subTest(status):
                # Somebody removes the files, and not with "ocre image rm", which refuses it
                target.move(layers, moved)
                try:
                    self.read_files_again()
                    self.assertCannotStart(
                        "c", "Image 'cli' does not exist", status)
                    if status == "EXITED":
                        # From the last time that it could start
                        self.assertEqual("3\n", self.ok("ocre wait c"))
                    elif target.reads_files_again:
                        self.refuses("ocre wait c",
                                     "Failed to wait for container: Container 'c' has not started")
                finally:
                    target.move(moved, layers)
                self.read_files_again()
                first.run("ocre start c")
                self.assertEqual("3\n", self.ok("ocre wait c"))

    @needs("can_change_files")
    def test_failed_start_with_restart_policy(self):
        # The user knows that it has failed, so it must not start later by itself
        layers, moved = f"{target.data}/images/layers", f"{target.data}/layers"
        # With "always", it also starts with the device if the user has stopped it
        policy = "always" if target.reads_files_again else "unless-stopped"
        self.ok(f"ocre run -d -n c --restart {policy} cli wait")
        self.ok("ocre kill c")
        target.move(layers, moved)
        try:
            self.read_files_again()
            self.assertCannotStart(
                "c", "Image 'cli' does not exist", "STOPPED")
        finally:
            target.move(moved, layers)
        self.read_files_again()
        first.wait(3 + (target.start_delay or 0))
        self.assertStatus(
            "STOPPED" if target.keeps_results else "CREATED", "c")
        self.ok("ocre start c")
        self.assertStatus("RUNNING", "c")

    @needs("can_change_files")
    @needs("can_signal_processes")
    def test_failed_restart_in_log(self):
        # The last try fails too. The reason has to be before the end of the log, or who follows it could miss it.
        layers = os.path.join(target.workdir, "images", "layers")
        moved = os.path.join(target.workdir, "layers")
        self.ok("ocre run -d -n c --restart on-failure:1 cli wait")
        processes = target.container_processes()
        os.rename(layers, moved)
        try:
            for process in processes:
                os.kill(process, signal.SIGKILL)
            self.assertIn("Failed to start container 'c': ",
                          self.ok("ocre logs -f c 2>&1", timeout=30))
        finally:
            os.rename(moved, layers)
        with open(os.path.join(target.workdir, "containers", "c", "log"), "rb") as f:
            self.assertEqual(b"\3" + bytes(7), f.read()[-8:])

    @needs("can_signal_processes")
    def test_current_directory(self):
        # The user can unmount or remove the directory where the command was typed
        self.ok("mkdir gone; (cd gone && ocre run -d -n c cli wait)")
        self.ok("rmdir gone")
        for process in target.supervisors() | target.container_processes():
            self.assertEqual("/", os.readlink(f"/proc/{process}/cwd"))

    @needs("can_signal_processes")
    def test_process_names(self):
        self.ok("ocre run -d -n web -e SECRET=1 cli wait")
        names = {}
        for process in target.supervisors() | target.container_processes():
            with open(f"/proc/{process}/cmdline", encoding="utf-8") as f:
                line = f.read().rstrip("\0")
            with open(f"/proc/{process}/comm", encoding="utf-8") as f:
                names[f.read().strip()] = line
            # The variables of the user are not in the place of the name anymore
            with open(f"/proc/{process}/environ", encoding="utf-8") as f:
                self.assertNotIn("=", f.read())
        self.assertEqual({"ocre-supervisor": "ocre: supervisor web",
                          "ocre-container": "ocre: container web (cli)"}, names)

    @needs("can_change_files")
    @needs("reads_files_again")
    def test_unreadable_container(self):
        self.ok("ocre create -n c -v data:/data cli write /data/a.txt hello")
        self.ok("ocre start c")
        self.ok("ocre wait c")
        config = os.path.join(target.workdir, "containers", "c", "config")
        moved = os.path.join(target.workdir, "config")
        # As if it belonged to another user, but this also works if the user is root
        os.rename(config, moved)
        os.symlink("config", config)
        reason = "Failed to open container 'c': Too many levels of symbolic links"
        try:
            self.assertEqual("ERROR", self.containers()["c"][0])
            for command in ("volume rm data", "image rm cli", "logs c", "start c", "rm c"):
                with self.subTest(command):
                    self.fails(f"ocre {command}", reason)
            self.refuses("ocre create -n c cli",
                         "Failed to create container: Container with ID 'c' already exists")
        finally:
            os.replace(moved, config)
        self.assertEqual("EXITED", self.containers()["c"][0])
        self.assertEqual("hello\n", self.ok(
            "ocre run --rm -v data:/data cli read /data/a.txt"))

    @needs("has_network")
    def test_not_executed(self):
        self.pull("outside")
        reason = "The program of the image cannot be executed: "
        self.assertIn(reason, first.run("ocre run -n c outside")[0])
        self.assertEqual("127\n", self.ok("ocre wait c"))
        self.ok("ocre rm c")
        # This succeeds, because it is only found out after the start
        self.ok("ocre create -d -n c outside")
        self.ok("ocre start c")
        self.assertEqual("127\n", self.ok("ocre wait c"))
        self.assertIn(reason, self.ok("ocre logs c"))
        self.ok("ocre rm c")
        first.run("ocre run --rm -n c outside")
        self.assertEqual({}, self.containers())

    @needs("can_change_files")
    def test_damaged_container(self):
        # The settings cannot be read, so Ocre does not know what the container uses. It must not hide it, or remove
        # something that it needs.
        self.ok("ocre run --rm -v data:/data cli write /data/a.txt hello")
        self.ok("ocre create -n c -v data:/data cli")
        config = f"{target.data}/containers/c/config"
        moved = f"{target.data}/config"
        damaged = f"{target.data}/damaged"
        # If this fails, nothing has changed yet
        target.write_file(damaged, "damaged")
        target.move(config, moved)
        try:
            target.move(damaged, config)
            self.read_files_again()
            # Without a daemon, there is also a line with the reason of the system
            self.assertIn("c\tERROR\t", self.ok("ocre ps"))
            for command in ("volume rm data", "image rm cli", "start c"):
                with self.subTest(command):
                    self.assertFalse(first.run(f"ocre {command}")[1])
            self.refuses("ocre create -n c cli",
                         "Failed to create container: Container with ID 'c' already exists")
        finally:
            target.delete_file(config)
            target.move(moved, config)
        self.read_files_again()
        self.assertStatus("CREATED", "c")
        self.assertEqual("hello\n", self.ok(
            "ocre run --rm -v data:/data cli read /data/a.txt"))

    @needs("can_change_files")
    def test_mount_disappears(self):
        # The source of a mount must exist each time that the container starts, for example a USB stick
        cases = (("-v {}:/a", True), ("-D /a=bind,src={}", True),
                 ("-v {}:/a:ro", False), ("-v {}:/a -D /b=null", False))
        paths = [target.create_directory(f"source{i}")
                 for i in range(len(cases))]
        for i, (options, _) in enumerate(cases):
            self.ok(
                f"ocre create -n c{i} {options.format(paths[i])} cli out hello")
        for path in paths:
            target.delete_directory(path)
        self.read_files_again()
        for i, (options, starts) in enumerate(cases):
            with self.subTest(options):
                if starts:
                    # The runtime engine opens a directory, so this can be tried again with a restart policy
                    self.assertIn(
                        "The program of the image cannot be executed: ", first.run(f"ocre start c{i}")[0])
                    self.assertEqual("127\n", self.ok(f"ocre wait c{i}"))
                else:
                    self.assertCannotStart(
                        f"c{i}", f"Cannot use '{paths[i]}': No such file or directory", "CREATED")
        for i, path in enumerate(paths):
            self.assertEqual(path, target.create_directory(f"source{i}"))
        self.read_files_again()
        for i, path in enumerate(paths):
            self.assertEqual("hello\n", self.ok(f"ocre start c{i}"))
            self.ok(f"ocre rm c{i}")
            target.delete_directory(path)
        self.refuses("ocre create -n c -v /does/not/exist:/a cli",
                     "Failed to create container: Cannot use '/does/not/exist': No such file or directory")
        self.assertEqual({}, self.containers())

    def test_exceptions(self):
        self.ok("ocre run -d -n other cli wait")
        for error in ("trap", "memory", "divide", "recurse", "call"):
            with self.subTest(error):
                first.run("ocre rm c")
                self.ok(
                    f"ocre create -d -n c cli out before {error} out after")
                # It can be started again
                for _ in range(2):
                    self.ok("ocre start c")
                    self.assertEqual("134\n", self.ok("ocre wait c"))
                    self.assertStatus("EXITED", "c")
                    logs = self.ok("ocre logs c")
                    self.assertTrue(logs.startswith("before\n"), logs)
                    self.assertNotIn("after", logs)
                self.ok("ocre rm c")
        # The others are not affected
        self.assertStatus("RUNNING", "other")

    def test_arguments(self):
        self.assertEqual("args\none\ntwo words\n-d\n--rm\n",
                         self.ok('ocre run --rm cli args one "two words" -d --rm'))

    def test_long_line(self):
        # Nothing is lost, also if the user pastes it
        text = "0123456789" * 20
        for _ in range(3):
            with first.paused():
                first.start_command(f"ocre run --rm cli out {text}")
            self.assertEqual((f"{text}\n", True), first.finish_command())

    def test_environment(self):
        self.assertEqual("A=1\nEMPTY=\nB=x=y\n", self.ok(
            "ocre run --rm -e A=1 -e EMPTY= -e B=x=y cli env"))

    @needs("has_network")
    def test_environment_without_value(self):
        self.pull("needs")
        # The command does not have it, so the one of the image is removed too
        options = "--no-need all --entrypoint /needs.wasm -e LEVEL"
        self.assertEqual("TEXT=a\nb\n", self.ok(
            f"ocre run --rm {options} needs env"))
        self.assertEqual("", self.ok("ocre run --rm -e MISSING cli env"))

    @needs("variable")
    def test_value_of_the_command(self):
        self.assertEqual("A=x=y\nEMPTY=\nB=2\n", self.ok(
            "A=x=y EMPTY= B=1 ocre run --rm -e A -e EMPTY -e B -e B=2 cli env"))

    @needs("variable")
    def test_environment_of_the_command(self):
        # The options have priority over these, and the container does not get them
        self.assertEqual("A=1\n", self.ok(
            "OCRE_WORKDIR=/does/not/exist OCRE_SOCKET=/does/not/exist ocre run --rm -e A=1 cli env"))
        self.assertIn(target.variable, first.run("ocre help")[0])

    def test_names(self):
        self.ok("ocre create -n c cli")
        self.refuses("ocre create -n c cli",
                     "Failed to create container: Container with ID 'c' already exists")
        # A name like an option would be taken for one by the other commands
        for name in ("A", "a/b", "..", ".a", "a:b", "'a b'", "a+", "-", "-q"):
            self.fails(f"ocre create -n {name} cli", "Invalid characters")
        for name in ("a-b_c.9", "0", "a-", "_"):
            self.assertEqual(f"{name}\n", self.ok(
                f"ocre create -n {name} cli"))
            self.ok(f"ocre rm {name}")
        # Without a name, there is a random one
        name = self.ok("ocre create cli").strip()
        self.assertEqual({"c", name}, set(self.containers()))
        expected = f"ID\tSTATUS\tIMAGE\n{name}\tCREATED\tcli\n"
        self.assertEqual(expected, self.ok(f"ocre ps {name}"))

    def test_create_with_options(self):
        # They are the same as for "ocre run", but nothing happens until it starts
        self.ok(
            "ocre create -d -i -n c -r wamr/wasip1 -e A=1 cli env out ready cat")
        self.assertStatus("CREATED", "c")
        self.assertEqual("c\n", self.ok("ocre start c"))
        self.wait_until_ready()
        first.start_command("ocre attach c")
        first.expect("Ctrl-C kills it.\n")
        first.wait(0.3)
        first.type("hello\r")
        first.expect("hello\n")
        first.expect("hello\n")
        first.type(CTRL_C)
        first.finish_command()
        self.assertEqual("A=1\nready\nhello\n", self.ok("ocre logs c"))
        directory = target.make_directory(first, "one")
        self.ok(f"ocre create -n other -k filesystem -v data:/data -v {directory}:/one cli "
                "write /one/a.txt 1 write /a.txt 2 read /a.txt")
        self.assertEqual(["data"], self.volumes())
        self.assertEqual("2\n", self.ok("ocre start other"))

    def test_several(self):
        # Two of them also fit in the boards with little memory
        names = ["a", "b"]
        for name in names:
            self.ok(f"ocre run -d -n {name} cli wait")
        self.assertEqual({name: ("RUNNING", "cli")
                         for name in names}, self.containers())
        self.ok("ocre kill b")
        self.assertEqual("137\n", self.ok("ocre wait b"))
        self.assertEqual({"a": "RUNNING", "b": "STOPPED"},
                         {name: status for name, (status, _) in self.containers().items()})

    def test_runtime(self):
        self.assertEqual("hello\n", self.ok(
            "ocre run --rm -r wamr/wasip1 cli out hello"))

    def test_several_capabilities(self):
        self.assertEqual("hello\n", self.ok(
            "ocre run --rm -k filesystem -k networking cli out hello"))

    def test_ocre_api(self):
        # It does not exist anymore, so tell the user what to use instead. The messages are the ones of
        # docs/containers/FromOcreApi.md.
        for command in ("create -n c -k ocre:api", "run -n c -k ocre:api", "run -d -n c -k filesystem -k ocre:api"):
            with self.subTest(command):
                self.refuses(f"ocre {command} cli out hello",
                             "Failed to create container: The capability 'ocre:api' does not exist anymore. Use virtual "
                             "files instead, with the option '-D'")
                self.assertEqual({}, self.containers())

    @needs("has_network")
    def test_ocre_api_image(self):
        # An old image that needs the functions
        self.ok("ocre run -d -n other cli wait")
        self.pull("old")
        for command in ("create", "run", "run -d", "create -k filesystem"):
            with self.subTest(command):
                self.fails(f"ocre {command} -n c old",
                           "Failed to create container: The image needs 'ocre_sleep' of 'ocre:api', which does not "
                           "exist anymore. Use virtual files instead\n")
        self.assertEqual({"other": ("RUNNING", "cli")}, self.containers())

    def test_mounts(self):
        one, two = (target.make_directory(first, name)
                    for name in ("one", "two"))
        options = f"-v {one}:/one -v {two}:/dir/two"
        self.ok(
            f"ocre run --rm {options} cli write /one/a.txt 1 write /dir/two/a.txt 2")
        # Nothing is left of the old content
        self.ok(
            f"ocre run --rm {options} cli write /one/a.txt long write /one/a.txt 1")
        # Another container sees the same
        self.assertEqual("2\n1\n", self.ok(
            f"ocre run --rm {options} cli read /dir/two/a.txt read /one/a.txt"))
        self.assertEqual(("", "104\n"), self.run_and_wait(
            f"{options} cli read /one/missing.txt"))
        # Without virtual files, the runtime engine only knows the directories, and not what is above them
        self.assertEqual(("", "104\n"), self.run_and_wait(
            f"{options} cli ls /"))
        self.assertEqual("one\ndir\ndev\n", self.ok(
            f"ocre run --rm {options} -D /dev/null=null cli ls /"))
        self.assertEqual(("", "104\n"), self.run_and_wait(
            "cli read /one/a.txt"))

    def test_read_only_mounts(self):
        one = target.make_directory(first, "one")
        self.ok("ocre run --rm -v data:/data cli write /data/a.txt volume")
        self.ok(f"ocre run --rm -v {one}:/one cli write /one/a.txt hello")
        file = f"{one}/a.txt"
        # The last one is the same file with another name
        options = f"-v {one}:/one:ro -v data:/data:ro -v {file}:/file:ro " \
            f"-v {one}//./a.txt:/rw"
        warning = "".join(
            f"Warning: The container can change {what}, "
            "because it is also mounted at '/rw', which is not read-only\n"
            for what in ("a part of '/one'", "'/file'"))
        self.assertEqual(f"{warning}hello\nvolume\nhello\n", self.ok(
            f"ocre run --rm {options} cli read /one/a.txt read /data/a.txt read /file"))
        for path in ("/one/a.txt", "/one/b.txt", "/data/a.txt", "/data/b.txt", "/file"):
            with self.subTest(path):
                self.assertEqual((warning, "104\n"), self.run_and_wait(
                    f"{options} cli write {path} changed"))
        self.assertEqual(f"{warning}changed\n", self.ok(
            f"ocre run --rm {options} cli write /rw changed read /one/a.txt"))
        # A volume is also in use if it is read-only
        self.ok("ocre create -n c -v data:/data:ro cli read /data/a.txt")
        self.refuses("ocre volume rm data",
                     "Failed to remove volume: Volume 'data' is used by container 'c'")
        self.assertEqual("volume\n", self.ok("ocre start c"))
        self.ok("ocre rm c")
        self.ok("ocre volume rm data")

    @needs("has_users")
    @needs("has_network")
    def test_mount_without_permission(self):
        directory = target.make_directory(first, "private")
        inside = target.make_directory(first, "private/inside")
        self.addCleanup(os.chmod, directory, 0o755)
        with target.limited_user() as (user, ocre):
            self.ok(f"{ocre} load {server.url('cli.tar')}")
            os.chmod(directory, 0)
            for path in (directory, inside):
                for command in ("create", "run", "run -d"):
                    self.fails(f"{ocre} {command} -n c -v {path}:/data cli",
                               f"Failed to create container: The user '{user}' cannot read '{path}'\n")
            self.assertEqual("ID\tSTATUS\tIMAGE\n", self.ok(f"{ocre} ps"))
            # It is checked again each time that the container starts
            os.chmod(directory, 0o755)
            for options in ("", "-d"):
                with self.subTest(options):
                    self.ok(f"{ocre} create {options} -n c -v {directory}:/data "
                            "cli out hello")
                    os.chmod(directory, 0)
                    self.fails(f"{ocre} start c",
                               f"Failed to start container: The user '{user}' cannot read '{directory}'\n")
                    self.assertIn("c\tCREATED\t", self.ok(f"{ocre} ps"))
                    os.chmod(directory, 0o755)
                    self.ok(f"{ocre} start c")
                    self.assertEqual("0\n", self.ok(f"{ocre} wait c"))
                    self.assertEqual("hello\n", self.ok(f"{ocre} logs c"))
                    self.ok(f"{ocre} rm c")
            # To read is enough. The container finds out that it cannot write.
            os.chmod(directory, 0o555)
            self.ok(
                f"{ocre} create -n c -v {directory}:/data cli write /data/a.txt hello")
            first.run(f"{ocre} start c")
            self.assertEqual("104\n", self.ok(f"{ocre} wait c"))
            self.ok(f"{ocre} rm c")

    def test_filesystem(self):
        self.assertEqual(("", "104\n"), self.run_and_wait(
            "cli write /a.txt hello"))
        # Each container has its own files
        self.assertEqual("hello\n", self.ok(
            "ocre run --rm -k filesystem cli write /a.txt hello read /a.txt"))
        self.assertEqual(("", "104\n"), self.run_and_wait(
            "-k filesystem cli read /a.txt"))

    def test_stream_is_not_a_directory(self):
        # 54 is ENOTDIR, and 76 says that the stream does not have this right
        for fd in range(3):
            output, _ = self.run_and_wait(
                f"-k filesystem cli mkdir {fd} ocre-test-directory")
            self.assertIn(output, ("error 54\n", "error 76\n"))

    def test_automatic_removal(self):
        self.assertEqual("hello\n", self.ok(
            "ocre run --rm -n c cli out hello"))
        self.assertEqual({}, self.containers())
        self.ok("ocre create --rm -n c cli out hello")
        self.assertStatus("CREATED", "c")
        self.assertIn("hello\n", self.ok("ocre start c"))
        self.assertEqual({}, self.containers())

    @needs("has_redirection")
    @needs("has_two_terminals")
    def test_list_while_containers_disappear(self):
        # A container with "--rm" can be gone at any moment. This is not an error.
        self.ok("ocre create -n c cli")
        # The shell of NuttX has no loops. The containers have a lower priority than the commands, so without the second
        # one, which waits, there could be too many of them for the memory of a device.
        commands = ["ocre run -d --rm cli", "ocre run --rm cli"]
        second.start_command(target.group(
            second, *commands * 20, "echo done"))
        # A board that writes its flash all the time needs more than two minutes
        deadline = time.monotonic() + 300
        while "done\n" not in second.screen:
            self.assertLess(time.monotonic(), deadline, second.screen)
            lines = self.ok("ocre ps").splitlines()
            self.assertEqual("ID\tSTATUS\tIMAGE", lines[0])
            for line in lines[1:]:
                self.assertRegex(line, r"^[a-z0-9]+\t[A-Z]+ *\tcli$")
            self.assertIn("c\tCREATED\tcli", lines)
            second.wait(0.01)
        # Every one was started, and the detached ones printed their ID. NuttX does not tell if a script succeeded.
        output, _ = second.finish_command()
        self.assertRegex(output, r"^([a-z0-9]+\n){20}done\n$")

    @needs("has_two_terminals")
    def test_automatic_removal_when_detached(self):
        self.ok("ocre run -d --rm -n c cli wait")
        with target.new_client(second):
            second.start_command("ocre wait c")
        self.ok("ocre kill c")
        # Who was already waiting gets the result, and nobody else
        self.assertEqual(("137\n", True), second.finish_command())
        self.refuses(
            "ocre wait c", "Failed to get container: Container 'c' does not exist")

    def test_detached_containers_remove_themselves(self):
        # Always the same name, so each one has to be gone before the next one
        for i in range(5):
            self.ok(f"ocre run -d --rm -n c cli out {i}")
            for _ in range(50):
                if not self.containers():
                    break
                first.wait(0.05)
            self.assertEqual({}, self.containers())
        # Until then, it is like any other container
        self.ok("ocre run -d --rm -n c cli wait")
        self.assertStatus("RUNNING", "c")
        self.refuses(
            "ocre rm c", "Failed to remove container: Container 'c' is running")
        self.refuses(
            "ocre start c", "Failed to start container: Container 'c' is already running")
        self.ok("ocre stop c")
        self.assertEqual({}, self.containers())

    def test_wait_again(self):
        self.ok("ocre run -d -n c cli exit 7")
        for _ in range(3):
            self.assertEqual("7\n", self.ok("ocre wait c"))

    @needs("has_two_terminals")
    def test_wait_in_another_terminal(self):
        self.ok("ocre run -d -n c cli wait")
        second.start_command("ocre wait c")
        second.wait(0.5)
        # Nothing appears until the end
        self.assertEqual("", second.screen.strip())
        self.ok("ocre kill c")
        self.assertEqual("137\n", self.ok("ocre wait c"))
        self.assertEqual(("137\n", True), second.finish_command())

    @needs("has_two_terminals")
    def test_two_at_once(self):
        # The options of one command must not appear in the other one
        for i in range(5):
            first.start_command(
                f"ocre run --rm -n a -e A={i} -e B=1 -v one:/one cli env")
            second.start_command(
                f"ocre run -n b -e C={i} -k filesystem --rm cli env")
            self.assertEqual((f"A={i}\nB=1\n", True), first.finish_command())
            self.assertEqual((f"C={i}\n", True), second.finish_command())


class ExitStatus(TestCase):
    """What a script gets from a command. The numbers are the ones of docs/using/cli/ocre.md."""

    def status(self, command, terminal=None):
        terminal = terminal or first
        terminal.run(command)
        return terminal.status

    def test_run(self):
        # Of the container, if somebody waits for it
        for code in (0, 1, 3, 125, 255):
            with self.subTest(code):
                self.assertEqual(code, self.status(
                    f"ocre run --rm cli exit {code}"))
        self.assertEqual(7, self.status("ocre run -n c cli exit 7"))
        self.assertEqual("7\n", self.ok("ocre wait c"))
        self.assertEqual(7, self.status("ocre start c"))
        self.assertEqual(7, self.status("ocre container start c"))
        self.ok("ocre rm c")
        # An error in the program
        self.assertEqual(134, self.status("ocre run --rm cli trap"))
        self.assertEqual(134, self.status(
            "ocre container run --rm cli trap"))
        self.assertEqual({}, self.containers())

    def test_detached(self):
        # Only the start counts, because nobody waits for the end
        self.assertEqual(0, self.status("ocre run -d -n c cli exit 3"))
        self.assertEqual("3\n", self.ok("ocre wait c"))
        self.assertEqual(0, self.status("ocre start c"))
        self.assertEqual("3\n", self.ok("ocre wait c"))
        # The command "wait" prints the exit code. Its own status tells if it could.
        self.assertEqual(0, self.status("ocre wait c"))

    @needs("has_two_terminals")
    def test_ended_by_another_command(self):
        for command, expected in (("kill", 137), ("stop", 143)):
            with self.subTest(command):
                second.start_command("ocre run --rm cli out ready wait")
                second.expect("ready\n")
                name = next(iter(self.containers()))
                self.ok(f"ocre {command} {name}")
                second.finish_command()
                self.assertEqual(expected, second.status)

    @needs("has_network")
    def test_not_executed(self):
        self.pull("outside")
        self.assertEqual(127, self.status("ocre run --rm outside"))

    def test_not_started(self):
        # This is not what a container returns, so a script can tell them apart
        self.ok("ocre run -d -n running cli wait")
        for command in ("ocre run", "ocre run -x cli", "ocre run -n", "ocre run missing",
                        "ocre run -n running cli", "ocre run -D /a=missing cli",
                        "ocre container run missing", "ocre start", "ocre start missing",
                        "ocre start running", "ocre container start missing"):
            with self.subTest(command):
                self.assertEqual(125, self.status(command))
        self.assertEqual(["running"], list(self.containers()))

    @needs("has_socket_option")
    def test_no_daemon(self):
        for command, expected in (("run cli", 125), ("start c", 125), ("ps", 1)):
            with self.subTest(command):
                self.assertEqual(expected, self.status(
                    f"{target.ocre} -H ./missing.sock {command}"))
                self.assertEqual(expected, self.status(
                    f"{target.ocre} -H unix://./missing.sock {command}"))
                # Nobody can have this port
                self.assertEqual(expected, self.status(
                    f"{target.ocre} -H tcp://127.0.0.1:0 {command}"))

    @needs("has_socket_option")
    def test_options_of_the_client(self):
        # They can come in any order
        self.ok("ocre --allow-tcp-without-key ps")
        self.ok(f"{target.ocre} --allow-tcp-without-key {target.options} -v ps")
        for options in ("-H", "-H ''", "-H http://a", "-H tcp://a:x", "-H tcp://192.0.2.1:1"):
            with self.subTest(options):
                self.assertEqual(1, self.status(f"{target.ocre} {options} ps"))

    @needs("has_workdir_option")
    def test_bad_working_directory(self):
        # What does not need it still works, and a script can tell a container from a problem of Ocre
        for command in ("version", "-v version", "help", "-v help"):
            with self.subTest(command):
                output = self.ok(
                    f"{target.ocre} -w /dev/null/a {command} 2>&1")
                self.assertIn(
                    "  shutdown " if "help" in command else "Mode: daemonless\n", output)
        statuses = {
            "run cli": 125, "container run cli": 125, "-v start c": 125, "-v container start c": 125,
            "ps": 1, "container ps": 1, "container": 1, "boot": 1, "-v shutdown": 1}
        for command, status in statuses.items():
            with self.subTest(command):
                self.assertEqual(status, self.status(
                    f"{target.ocre} -w /dev/null/a {command}"))
        self.fails("ocre -v boot now", "boot' does not take arguments")

    @needs("has_workdir_option")
    def test_automatic_removal_without_files(self):
        # Wherever it fails because no more files can be open, nothing is left
        results = {}
        for limit in range(4, 32):
            # The search for lost memory needs files too, and waits forever without them
            results[limit] = self.status(
                f"(ulimit -n {limit}; export ASAN_OPTIONS=\"$ASAN_OPTIONS:detect_leaks=0\"; "
                f"exec {target.ocre} {target.options} run --rm cli exit 3) 2> /dev/null")
            self.assertEqual({}, self.containers(), results)
        self.assertEqual({3, 125}, set(results.values()), results)
        self.assertEqual(3, results[31], results)

    @needs("has_workdir_option")
    def test_no_working_directory(self):
        # The program ends before it reads the command
        self.ok("echo text > file.txt")
        for command, status in (("run cli", 125), ("start c", 125), ("ps", 1)):
            with self.subTest(command):
                self.assertEqual(status, self.status(
                    f"{target.ocre} -w ./file.txt {command}"))
        self.ok("rm file.txt")

    def test_failures(self):
        self.ok("ocre create -n c cli")
        for command in ("ocre", "ocre nothing", "ocre -x ps", "ocre container", "ocre image", "ocre volume",
                        "ocre create", "ocre create -n c cli", "ocre create missing",
                        "ocre wait c", "ocre wait missing", "ocre kill c", "ocre stop c", "ocre pause c",
                        "ocre unpause c", "ocre attach c", "ocre rm missing", "ocre ps missing",
                        "ocre logs missing", "ocre image rm missing", "ocre volume rm missing",
                        "ocre save missing"):
            with self.subTest(command):
                self.assertEqual(1, self.status(command))
        for command in ("ocre help", "ocre version", "ocre ps", "ocre images", "ocre volume ls", "ocre rm c"):
            with self.subTest(command):
                self.assertEqual(0, self.status(command))


class CtrlC(TestCase):
    """The user does not want to wait anymore"""

    def interrupt(self, terminal):
        """This is not a failure, so there is no message about one"""
        terminal.type(CTRL_C)
        output, success = terminal.finish_command()
        self.assertFalse(success)
        self.assertNotIn("Failed", output)

    def test_run(self):
        first.start_command("ocre run -n c cli out hello wait")
        first.expect("hello\n")
        self.interrupt(first)
        # As for any other command that the user interrupts
        self.assertEqual(target.interrupted_status, first.status)
        self.assertEqual("137\n", self.ok("ocre wait c"))
        # The same for one that already exists, and that never waits
        self.ok("ocre rm c")
        what = "busy" if target.has_preemption else "wait"
        self.ok(f"ocre create -n c cli out hello {what}")
        first.start_command("ocre start c")
        first.expect("hello\n")
        self.interrupt(first)
        self.assertEqual("137\n", self.ok("ocre wait c"))

    # On NuttX, the two commands share the variables that are not on their stacks
    @needs("has_two_terminals")
    def test_two_commands(self):
        for order in ((first, second), (second, first)):
            for name, terminal in zip("ab", order):
                terminal.start_command(
                    f"ocre run -n {name} cli out hello wait")
                terminal.expect("hello\n")
            for i, terminal in enumerate(order):
                with self.subTest(order.index(first), terminal=i):
                    self.interrupt(terminal)
                    self.assertEqual(
                        target.interrupted_status, terminal.status)
                    self.assertEqual("137\n", self.ok(
                        f"ocre wait {'ab'[i]}", terminal))
                    if i == 0:
                        self.assertStatus("RUNNING", "b", terminal)
            self.ok("ocre rm a")
            self.ok("ocre rm b")

    def test_automatic_removal(self):
        first.start_command("ocre run --rm -n c cli out hello wait")
        first.expect("hello\n")
        self.interrupt(first)
        for _ in range(50):
            if not first.run("ocre wait c")[1]:
                break
            first.wait(0.1)
        self.assertEqual({}, self.containers())

    def test_wait(self):
        self.ok("ocre run -d -n c cli wait")
        first.start_command("ocre wait c")
        first.wait(0.5)
        self.interrupt(first)
        # This was only about the command
        self.assertStatus("RUNNING", "c")
        self.assertEqual("c\n", self.ok("ocre kill c"))
        self.assertEqual("137\n", self.ok("ocre wait c"))

    def test_logs(self):
        # Not every terminal sends a signal for Ctrl-C, so the command has to look for it
        self.ok("ocre run -d -n c cli tick")
        for terminal, line in ((first, "tick 020\n"), (second, "tick 040\n")):
            if terminal:
                with self.subTest(line):
                    terminal.start_command("ocre logs -f c")
                    # Some seconds later, it still follows
                    terminal.expect(line)
                    self.interrupt(terminal)
                    self.assertEqual(
                        target.interrupted_status, terminal.status)
        self.assertStatus("RUNNING", "c")


@needs("is_nuttx")
class NuttxDaemon(TestCase):
    """ocred in NuttX, which is a program that the user starts"""

    def setUp(self):
        super().setUp()
        self.addCleanup(self.start_if_needed)

    def start_if_needed(self):
        """A test that fails could leave it stopped"""
        if not target.is_daemon_running():
            target.start_daemon()

    def stop_daemon(self):
        target.stop_daemon()
        self.fails("ocre ps", "Is it running?")
        self.assertEqual(1, first.status)
        self.fails("ocre run cli", "Is it running?")
        self.assertEqual(125, first.status)
        # This does not need it
        self.ok("ocre version")

    def test_start_again(self):
        before = self.images()
        self.ok("ocre run -d -n always --restart always cli wait")
        self.ok("ocre run -d -n paused cli wait")
        self.ok("ocre pause paused")
        self.ok("ocre create -n created cli")
        self.ok("ocre run -d --rm -n gone cli wait")
        for _ in range(3):
            self.stop_daemon()
            target.start_daemon()
            # As after a restart of the device
            self.assertEqual({name: ("CREATED", "cli")
                             for name in ("always", "created", "paused")}, self.containers())
            self.assertEqual(before, self.images())
            self.assertEqual("hello\n", self.ok(
                "ocre run --rm cli out hello"))
            # The end of ocred is not the same as "ocre stop"
            for _ in range(100):
                if self.containers()["always"][0] == "RUNNING":
                    break
                first.wait(0.2)
            self.assertStatus("RUNNING", "always")
            self.assertStatus("CREATED", "paused")

    def test_killed(self):
        # All the programs have the same variables in NuttX. Its threads and signal handlers are gone, but what it knows
        # about them is still there for the next one.
        port = target.choose_port()
        containers = {
            "input": "-i cli out ready cat",
            "server": f"-D /s=tcp_server,port={port} cli open /s out ready serve /s 1",
            "stream": "-D /s=stream,name=x,server cli open /s out ready serve /s 1",
            "topic": "-D /t=messages,topic=a cli out ready read /t",
        }
        for i in range(3):
            for name, options in containers.items():
                command = f"run -d -n {name} {options}"
                if i:
                    command = f"start {name}"
                self.ok(f"ocre {command}")
                self.wait_until_ready(name)
            # Also its threads that wait now can be interrupted
            if i < 2:
                target.stop_daemon(9)
                target.start_daemon()
        self.assertEqual("hello\n", self.ok(
            f"ocre run --rm -D /c=tcp_client,dst=127.0.0.1,port={port} cli connect /c put /c hello next /c 1"))
        self.assertEqual("0\n", self.ok("ocre wait server"))
        for name in ("input", "stream", "topic"):
            self.ok(f"ocre kill {name}")
            self.assertEqual("137\n", self.ok(f"ocre wait {name}", timeout=10))

    @needs("has_network")
    @needs("has_two_terminals")
    def test_killed_while_it_downloads(self):
        server.slow_started.clear()
        second.start_command(f"ocre load {server.url('slow.tar')}")
        self.assertTrue(server.slow_started.wait(20),
                        "There is no download")
        target.stop_daemon(9)
        target.start_daemon()
        second.finish_command()
        # Nobody downloads anymore
        self.ok(f"ocre load -t other {server.url('cli.tar')}", timeout=60)
        self.ok("ocre image rm other")

    def test_only_one(self):
        self.fails("ocred", "ocred is already running")
        self.fails("ocred -x", "Usage: ")
        self.fails("ocred x", "Unexpected argument 'x'")
        self.assertIn("  -w WORKDIR  ", self.ok("ocred -h"))
        self.fails("ocred -w", "Usage: ")
        # The other one keeps its working directory
        self.fails("ocred -w /tmp/other", "ocred is already running")
        self.ok("ocre run --rm cli")

    def test_containers_can_finish(self):
        directory = target.make_directory(first, "stop")
        self.ok(f"ocre run -d -n clean -v {directory}:/dir cli "
                "on-stop continue out ready wait write /dir/a.txt goodbye")
        self.ok("ocre run -d -n slow cli on-stop ignore out ready wait")
        for name in ("clean", "slow"):
            self.wait_until_ready(name)
        start = time.monotonic()
        self.stop_daemon()
        # It waited for the second one, but not for as long as it wants. The clock of NuttX is slower in QEMU.
        self.assertGreater(time.monotonic() - start, 9)
        self.assertLess(time.monotonic() - start, 40)
        target.start_daemon()
        self.assertEqual("goodbye\n", self.ok(
            f"ocre run --rm -v {directory}:/dir cli read /dir/a.txt"))

    def priorities(self):
        """The priority of each thread of ocred, and the ones of the other programs, such as the shell"""
        lines = [line.split() for line in self.ok("ps").splitlines()]
        thread, program, priority, kind = map(
            lines[0].index, ("TID", "PID", "PRI", "TYPE"))
        daemon, = [line[program]
                   for line in lines if line[kind:kind + 1] == ["Task"] and line[-1] == "ocred"]
        return ({line[thread]: int(line[priority]) for line in lines[1:] if line[program] == daemon},
                [int(line[priority]) for line in lines[1:] if line[program] != daemon and line[kind] == "Task"])

    @needs("has_network")
    @needs("has_test_options")
    def test_busy_containers(self):
        # NuttX always runs the thread with the highest priority. So everything that controls the containers has to be
        # above them: ocred, also what it does for a command, the shell and the ocre command.
        self.pull("threads")
        # A command that is not complete yet
        first.run("request &")
        first.wait(0.5)
        first.synchronize()
        daemon, programs = self.priorities()
        # Its threads stay for the next request
        self.assertLessEqual(2, len(daemon))
        self.assertEqual(1, len(set(daemon.values())), daemon)
        self.ok("ocre run -d -n busy cli out ready busy")
        self.wait_until_ready("busy")
        self.ok("ocre run -d -n threads threads")
        # The second one creates another thread. ocred can also have more threads of its own now, if a command took longer.
        server, = set(daemon.values())
        for _ in range(20):
            first.wait(0.5)
            threads, _ = self.priorities()
            containers = [threads[thread] for thread in threads
                          if thread not in daemon and threads[thread] != server]
            if len(containers) == 3:
                break
        self.assertEqual(3, len(containers))
        self.assertEqual(1, len(set(containers)), containers)
        self.assertLess(max(containers), min([*daemon.values(), *programs]))
        # All the commands work, and also another container
        self.assertStatus("RUNNING", "busy")
        self.assertEqual("hello\n", self.ok(
            "ocre run --rm cli out hello"))
        self.assertEqual("busy\n", self.ok("ocre kill busy"))
        self.assertEqual("137\n", self.ok("ocre wait busy"))
        # Otherwise, it keeps its place until ocred does not wait for the rest of it anymore
        self.ok("pkill -9 request")

    @needs("has_two_terminals")
    def test_input_after_a_restart(self):
        # Each container reads from the terminal that starts it, although ocred did not create them
        for name in ("a", "b"):
            self.ok(
                f"ocre create -n {name} cli out ready line line")
        self.stop_daemon()
        target.start_daemon()
        for terminal, name in ((first, "a"), (second, "b")):
            terminal.start_command(f"ocre start {name}")
            terminal.expect("ready\n")
        for text in ("one", "two"):
            first.type(text + "\r")
            second.type(text + "\r")
            # The terminal shows what is typed, and the container writes it
            first.expect(f"{text}\n{text}\n")
            second.expect(f"{text}\n{text}\n")
        for terminal in (first, second):
            self.assertTrue(terminal.finish_command()[1])

    @needs("has_two_terminals")
    def test_waiting_containers_when_it_stops(self):
        directory = target.make_directory(first, "restart")
        first.run(f"rm {directory}/go.txt")
        # It fails until the file is there, and then it runs forever
        self.ok(
            f"ocre run -d -n c -v {directory}:/dir --restart always cli out again read /dir/go.txt wait")
        self.ok("ocre run -d --rm -n removed cli wait")
        second.start_command("ocre logs -f c")
        # The next start is 3.2 seconds after this one
        for _ in range(6):
            second.expect("again\n")
        self.ok(f"echo go > {directory}/go.txt")
        start = time.monotonic()
        self.stop_daemon()
        # It does not start again while ocred waits for the other terminal. Then it would be killed after 10 seconds.
        self.assertLess(time.monotonic() - start, 5)
        second.finish_command()
        target.start_daemon()
        self.assertEqual({"c"}, set(self.containers()))

    @needs("has_two_terminals")
    def test_input_while_containers_disappear(self):
        # The next command closes the input of a container that was removed, and then uses its number again. But who
        # started the container could still be about to give it back.
        for i in range(10):
            second.start_command("ocre run --rm cli")
            second.wait(i * 0.02)
            first.start_command(
                f"ocre run --rm -n c{i} cli out ready cat")
            first.expect("ready\n")
            self.assertTrue(second.finish_command()[1])
            for text in ("one", "two"):
                first.type(text + "\r")
                first.expect(f"{text}\n{text}\n", 5)
            first.type(CTRL_C)
            # Until it has ended, it could also read the next line. With --rm, it can already be gone.
            second.run(f"ocre wait c{i}")
            self.assertFalse(first.finish_command()[1])

    @needs("has_two_terminals")
    def test_commands_when_it_stops(self):
        self.ok("ocre run -d -n c cli tick")
        second.start_command("ocre logs -f c")
        second.expect("tick 002\n")
        self.stop_daemon()
        second.finish_command()
        target.start_daemon()
        self.assertStatus("CREATED", "c", second)

    @needs("has_test_options")
    def test_silent_client(self):
        # A program that connects and sends nothing gives its place back after 10 seconds
        for _ in range(8):
            first.run("request &")
        first.wait(0.5)
        self.fails("ocre run cli", "Too many commands are running")
        self.assertEqual(125, first.status)
        first.wait(11)
        first.synchronize()
        self.ok("ocre ps")
        # And it does not keep ocred from ending
        first.run("request &")
        first.wait(0.5)
        start = time.monotonic()
        self.stop_daemon()
        self.assertLess(time.monotonic() - start, 30)
        first.wait(0.5)
        first.synchronize()
        target.start_daemon()

    def request(self, text, options=""):
        """What ocred answers to a client that is not the ocre command. This command has % instead of line feeds."""
        return self.answer(f'{options} "ocre 1 {text}%%"')

    def answer(self, arguments):
        # Not on the terminal, where ocred writes its own messages
        self.ok(f"request {arguments} > /tmp/answer.txt")
        return self.ok("cat /tmp/answer.txt; rm /tmp/answer.txt")

    @needs("has_test_options")
    def test_invalid_requests(self):
        # The rules are in the unit tests. This is what a client in another language gets.
        self.assertRegex(self.request("info"),
                         r"^ocre 1 ok\nversion=.+\nworkdir=/.+\n\n$")
        for options, text, expected in (
                ("", "hello%%", "malformed\nmessage=This is not a message of Ocre"),
                ("", "ocre 2 info%%", "version\nmessage=ocred speaks version 1 of the protocol, and the client speaks "
                 "version 2"),
                ("", "ocre 1 nothing%%",
                 "unknown_request\nmessage=There is no request 'nothing'"),
                # The files are only counted for a request that ocred knows completely
                ("", "ocre 1 start%id=c%other=1%%",
                 "unknown_field\nmessage=The request 'start' has no field 'other'"),
                ("", "ocre 1 start%id=c%streams=inside%%",
                 "unknown_field\nmessage=The field 'streams' is not possible here"),
                ("", "ocre 1 start%id=c%%",
                 "malformed\nmessage=Expected 3 file descriptors, but got 0"),
                ("-f 2", "ocre 1 logs%id=c%%",
                 "malformed\nmessage=Expected 3 file descriptors, but got 2"),
                ("-f 3", "ocre 1 info%%",
                 "malformed\nmessage=Expected 0 file descriptors, but got 3"),
                ("-l 6000", "ocre 1 kill%id=",
                 "too_large\nmessage=The request is larger than 4096 bytes"),
                # More than what the socket can keep
                ("-f 3 -l 3000", "ocre 1 logs%id=",
                 f"not_found\nmessage=Container '{'a' * 3000}' does not exist")):
            with self.subTest(text):
                self.assertEqual(
                    f"ocre 1 error {expected}\n\n", self.answer(f'{options} "{text}"'))
        # Who only wants to be sure that ocred gets the request does not have to wait
        self.ok('request -c "ocre 1 create%image=cli%id=c%%"')
        self.assertStatus("CREATED", "c")

    @needs("has_test_options")
    def test_reasons(self):
        # The code is for a program, and the text is what the ocre command shows
        self.ok("ocre run -d -n c cli wait")
        other = "not_found\nmessage=Container 'other' does not exist"
        for text, expected in (
                ("containers%id=other", other),
                ("kill%id=other", other),
                ("create%image=cli%id=c",
                 "exists\nmessage=Container with ID 'c' already exists"),
                ("create%image=other",
                 "not_found\nmessage=There is no local image 'other'. To download one, give the full name, such as "
                 "ghcr.io/user/other"),
                ("remove%id=c", "in_use\nmessage=Container 'c' is running"),
                ("remove_image%name=cli",
                 "in_use\nmessage=Image 'cli' is used by container 'c'"),
                ("unpause%id=c", "not_running\nmessage=Container 'c' is not paused"),
                ("stop%id=c%wait=1x",
                 "failed\nmessage='1x' is not a number of milliseconds"),
                ("kill%id=c%wait=x", "failed\nmessage='x' is not a number of milliseconds"),
                ("create%image=cli%device=/a=missing", "failed\nmessage=There is no driver 'missing'")):
            with self.subTest(text):
                self.assertEqual(
                    f"ocre 1 error {expected}\n\n", self.request(text))
        # None of them has changed anything
        self.assertStatus("RUNNING", "c")
        self.assertEqual("ocre 1 ok\n\n", self.request("kill%id=c"))
        self.assertEqual("ocre 1 ok\nsignal=9\n\n", self.request("wait%id=c"))
        self.assertEqual("ocre 1 error not_running\nmessage=Container 'c' is not running\n\n",
                         self.request("attach%id=c", "-f 3"))

    @needs("has_test_options")
    def test_remove_while_nobody_reads_the_logs(self):
        # ocred needs the list of the containers to start them. It must not wait for a user who stopped the output of a
        # terminal, because then nobody else gets an answer either.
        self.ok("ocre run -d -n boot --restart always cli wait")
        self.stop_daemon()
        target.start_daemon()
        self.ok("ocre run -d -n c cli repeat 300")
        self.ok("ocre wait c")
        first.run("ocre logs c | request -w 40000 &")
        first.wait(0.5)
        first.start_command("ocre rm c")
        first.finish_command(timeout=5)
        # CONFIG_OCRE_START_DELAY
        first.wait(5)
        self.assertEqual({"boot": ("RUNNING", "cli")}, self.containers())
        self.ok("pkill -9 request")
        first.wait(0.5)
        first.synchronize()

    @needs("has_test_options")
    def test_client_leaves(self):
        # At any time: before ocred has the request, before the container starts, and later
        self.ok("ocre create -n c cli wait")
        for delay_ms in (0, 1, 2, 5, 10, 50):
            self.ok(f'request -c -w {delay_ms} -f 3 "ocre 1 start%id=c%%"')
            # The runtime engine needs up to one second. Any other command would remind ocred of the container.
            first.wait(2.5)
            self.assertNotEqual("RUNNING", self.containers()["c"][0])
        self.assertStatus("STOPPED", "c")
        self.assertEqual("137\n", self.ok("ocre wait c"))

    def log_in_again(self):
        global second
        self.ok("mv /data/saved /data/passwd")
        second = target.open_terminal()

    @needs("has_two_terminals")
    def test_no_login_without_a_user(self):
        # Everybody gets the same firmware. As on a new device, there is no file with passwords at first.
        second.close()
        self.ok("mv /data/passwd /data/saved")
        self.addCleanup(self.log_in_again)
        for command in ("", "echo -n > /data/passwd", "echo root::0:0:/ > /data/passwd"):
            if command:
                self.ok(command)
            for user in ("root", "admin", "test"):
                # The client also tries it without any password first
                for password in ("", user):
                    with self.assertRaises(Ended) as context:
                        target.log_in(user, password).close()
                    self.assertIn("Permission denied", str(context.exception))
        self.ok("rm /data/passwd")

    @needs("has_two_terminals")
    def test_ssh_server_again(self):
        # Its global variables keep their values. So without our patch, it had one more file with a key each time, and
        # damaged the memory. It only allows 6 of them.
        global second
        second.close()
        # The session has the same name. If it ends while pkill runs, pkill fails.
        while len(self.ok("pidof dropbear").split()) > 1:
            first.wait(0.1)
        for _ in range(8):
            self.ok("pkill -15 dropbear")
            while first.run("pidof dropbear")[1]:
                first.wait(0.1)
            target.start_ssh_server()
        second = target.open_terminal()
        self.assertEqual(("hello\n", True), second.run("echo hello"))

    def test_ctrl_c_ends_a_pipeline(self):
        # The first command writes nothing, so it would not notice that the other one is gone
        self.ok("ocre run -d -n c cli wait")
        for terminal in filter(None, (first, second)):
            terminal.start_command(
                "ocre wait c | ocre run --rm -n other cli out ready cat")
            terminal.expect("ready\n")
            terminal.type(CTRL_C)
            self.assertFalse(terminal.finish_command()[1])
            deadline = time.monotonic() + 5
            while first.run("pidof ocre")[1]:
                self.assertLess(time.monotonic(), deadline,
                                "A command still runs")
            self.assertStatus("RUNNING", "c")

    @needs("has_two_terminals")
    def test_end_commands_with_a_signal(self):
        # The other way to interrupt them
        self.ok("ocre run -d -n c cli out ready wait")
        for command, name, status in (("ocre logs -f c", "c", "RUNNING"),
                                      ("ocre run -n other cli out ready wait", "other", "STOPPED")):
            with self.subTest(command):
                second.start_command(command)
                second.expect("ready\n")
                self.ok("pkill -15 ocre")
                self.assertFalse(second.finish_command()[1])
                if status == "STOPPED":
                    self.assertEqual("137\n", self.ok(f"ocre wait {name}"))
                self.assertStatus(status, name)

    @needs("has_test_options")
    def test_client_does_not_read(self):
        # The socket keeps 1024 bytes, so the list does not fit
        names = [f"a-container-with-a-long-name-{i:02}" for i in range(25)]
        for name in names:
            self.ok(f"ocre create -n {name} cli")
        answer = self.request("containers", "-w 2000")
        self.assertGreater(len(answer), 1500)
        self.assertEqual(names, re.findall("^id=(.*)$", answer, re.MULTILINE))
        # The others do not wait for it, and it cannot keep its place
        for _ in range(8):
            first.run('request -w 14000 "ocre 1 containers%%" > /dev/null &')
        first.wait(0.5)
        self.fails("ocre ps", "Too many commands are running")
        first.wait(11)
        self.assertEqual(sorted(names), sorted(self.containers()))
        first.wait(3)
        first.synchronize()

    @needs("has_test_options")
    def test_client_reads_the_answer_later(self):
        # It has the oldest connection, but the one of a client that has read everything goes first
        self.ok("ocre run -d -n c cli wait")
        first.run('request -c -w 60000 "ocre 1 info%%" &')
        first.wait(0.5)
        first.run('request -k 60000 "ocre 1 info%%" > /tmp/read.txt &')
        for _ in range(6):
            first.run("ocre wait c &")
        # Until all of them are connected, there is still a place
        deadline = time.monotonic() + 20
        while "ocre 1 error closing" not in first.run("cat /tmp/read.txt")[0]:
            self.assertLess(time.monotonic(), deadline)
            self.assertStatus("RUNNING", "c")
        # Now it is the only one, and it cannot keep its place
        first.run("ocre wait c &")
        first.wait(0.5)
        self.assertStatus("RUNNING", "c")
        # What the others print when they end can be anywhere in the output
        first.run("ocre kill c")
        first.run("pkill -9 request")
        first.wait(0.5)
        first.synchronize()
        self.ok("ocre rm c")
        self.ok("rm /tmp/read.txt")

    def start_with_messages(self):
        """What ocred has to tell goes to its standard error. Here, this is a file."""
        self.ok("ocred 2> /tmp/ocred.txt &")
        for _ in range(50):
            if first.run("ocre ps")[1]:
                break
            first.wait(0.1)

    def read_messages(self):
        """Stop it, and return what it has told"""
        self.ok("pkill -15 ocred")
        while target.is_daemon_running():
            first.wait(0.2)
        messages = self.ok("cat /tmp/ocred.txt")
        self.ok("rm /tmp/ocred.txt")
        return messages

    def test_messages(self):
        self.stop_daemon()
        self.start_with_messages()
        # The reason of a failure is only for who sent the command
        self.refuses("ocre create -D /a=missing cli",
                     "Failed to create container: There is no driver 'missing'")
        # Our firmware always has the remote control, but nobody has created the file
        self.assertRegex(self.read_messages(),
                         r"^Ocre daemon started, listening on '.+'\n"
                         r"The remote control is off, because there is no file '/data/ocre\.key'\n"
                         r"Ocre daemon stopping\n$")

    def test_wrong_key_file(self):
        self.stop_daemon()
        target.write_file("/data/ocre.key", "this is not a key")
        try:
            self.start_with_messages()
            # Nobody can use it, and the rest works
            self.assertRegex(self.read_messages(),
                             r"^Ocre daemon started, listening on '.+'\n"
                             r"There is no remote control: Line 1 of the key file '/data/ocre\.key' is not valid.+\n"
                             r"Ocre daemon stopping\n$")
        finally:
            target.delete_file("/data/ocre.key")

    def test_places_after_ctrl_c(self):
        # ocred still has to notice that nobody waits anymore, but the container goes on
        self.ok("ocre run -d -n c cli wait")
        for _ in range(8):  # CONFIG_OCRE_MAX_COMMANDS
            first.start_command("ocre wait c")
            first.wait(0.5)
            first.type(CTRL_C)
            self.assertFalse(first.finish_command()[1])
        deadline = time.monotonic() + 5
        while not first.run("ocre ps")[1]:
            self.assertLess(time.monotonic(), deadline, "The places are lost")
        self.assertStatus("RUNNING", "c")

    def test_too_many_commands(self):
        self.ok("ocre run -d -n c cli wait")
        for _ in range(8):
            first.run("ocre wait c &")
        first.wait(0.5)
        self.fails("ocre ps", "Too many commands are running")
        # Without ocre, there would be no other way to end them than Ctrl-C or this
        self.stop_daemon()
        first.wait(0.5)
        first.synchronize()
        target.start_daemon()


@needs("can_fill_storage")
class FullStorage(TestCase):
    """The flash of a device is small, so users will see this. Nothing may break, and removing something must help."""

    def test_full_storage(self):
        self.ok("ocre image prune")
        self.ok("ocre run --rm -v data:/data cli write /data/a.txt before")
        self.ok("ocre create -n old -v data:/data cli read /data/a.txt")
        # It stays, because its directory would be free again. The second file takes what was too small for the first.
        self.ok(
            "ocre create -n filler -v full:/full cli fill /full/a 64 fill /full/b 2")
        # A flash is slow
        output, success = first.run("ocre start filler", 600)
        self.assertEqual(("error 51\nerror 51\n", True), (output, success))
        images_before = self.images()
        # A file ends where its next block has no space, but a small container can still have some
        names = {"old", "filler"}
        while first.run(f"ocre create -n small{len(names)} cli")[1]:
            names.add(f"small{len(names)}")
            self.assertLess(len(names), 12)

        for restarted in (False, True):
            if restarted and not target.can_crash:
                break
            with self.subTest(restarted=restarted):
                if restarted:
                    self.restart_device()
                self.assertEqual(names, set(self.containers()))
                # Nothing of these is left
                for command in ("create -n new cli", "run -n new cli out hello", "run -n new -v new:/new cli out hello"):
                    output, success = first.run(f"ocre {command}")
                    self.assertFalse(success, command)
                    self.assertIn("space", output)
                self.assertEqual(names, set(self.containers()))
                self.assertEqual(["data", "full"], sorted(self.volumes()))
                if target.has_network:
                    self.fails(
                        f"ocre load {server.url('needs.tar')}", "space")
                self.assertEqual(images_before, self.images())
                # What was there goes on
                self.assertEqual("before\n", self.ok("ocre start old"))

        for name in names - {"old"}:
            self.ok(f"ocre rm {name}")
        self.ok("ocre volume rm full")
        self.assertEqual("hello\n", self.ok(
            "ocre run --rm -v new:/new cli write /new/a.txt hello read /new/a.txt"))
        self.assertEqual("before\n", self.ok("ocre start old"))


@needs("has_used_memory")
class Memory(TestCase):
    """Nothing keeps memory after its end. The daemon and the supervisors on Linux have tests of their own."""

    def start_threads(self):
        """ocred keeps a thread for each command that has run at the same time as others. It needs no more than these. With
        the remote control, this can also happen to commands one after the other. Returns how long a command needs."""
        start = time.monotonic()
        self.ok("ocre ps")
        delay = time.monotonic() - start + 0.5
        # In the remote control, one place has to stay free for the next command
        count = 5 if target.has_background_commands else 0
        if target.remote_places:
            count = min(count, target.remote_places - 1)

        self.ok("ocre run -d -n c cli wait")
        for _ in range(count):
            first.run("ocre wait c &")
        first.wait(delay)
        # They end now, and what they and the shell say about it can be anywhere in the output. Only a container that has
        # ended can be removed.
        first.run("ocre kill c")
        first.wait(delay)
        first.synchronize()
        self.ok("ocre rm c")
        return delay

    def used_memory(self):
        """When a command ends, the device still has its connection for a moment, and this needs 30 KB with encryption. So
        this is the lowest number of two seconds."""
        deadline = time.monotonic() + 2
        used = target.used_memory()
        while time.monotonic() < deadline:
            first.wait(0.2)
            used = min(used, target.used_memory())
        return used

    def test_memory(self):
        self.start_threads()
        commands = ("ocre ps", "ocre run --rm -k filesystem cli write /a.txt hello", "ocre nothing",
                    "ocre create -n a -e", "ocre run -d -n c cli out hello", "ocre wait c", "ocre logs c",
                    "ocre rm c")
        for command in commands * 2:
            first.run(command)
        before = self.used_memory()
        for command in commands * 10:
            first.run(command)
        self.assertLess(self.used_memory() - before, 4096)
        # The number shows something
        self.ok("ocre create -n a cli")
        self.assertGreater(self.used_memory() - before, 8192)

    def test_memory_after_ctrl_c(self):
        # The system gets back the memory and the files of a program that Ctrl-C ends
        commands = ("ocre run --rm cli out ready wait", "ocre logs -f c", "ocre stop c", "ocre wait c",
                    "ocre attach c")

        # Ctrl-C before a command has even sent its request would test nothing, and then "ocre stop" does not stop it. With
        # the remote control of a board, this takes the longest.
        delay = self.start_threads()

        def interrupt():
            self.ok(
                "ocre run -d -n c cli on-stop ignore out ready wait")
            for command in commands:
                first.start_command(command)
                if command.startswith("ocre run"):
                    # Before it starts, nobody would remove the container
                    first.expect("ready\n")
                else:
                    first.wait(delay)
                first.type(CTRL_C)
                first.finish_command()
            # On a computer that is very busy, Ctrl-C can still be faster than the request of "ocre stop". Then the container
            # is running.
            first.run("ocre kill c")
            self.ok("ocre wait c")
            self.ok("ocre rm c")

        interrupt()
        before = self.used_memory()
        for _ in range(8):
            interrupt()
        self.assertLess(self.used_memory() - before, 2048)


# A client that only knows the protocol: two functions, and the file that is ready for select() if there is an answer
Connection = collections.namedtuple("Connection", "send receive file")


@needs("remote_address")
class Remote(TestCase):
    """What only happens to clients in the network. Everything else is tested through the same address."""

    def connect(self):
        """A connection without the program"""
        host, port = target.remote_address.removeprefix("tcp://").split(":")
        client = socket.create_connection((host, int(port)), 20)
        self.addCleanup(client.close)
        return client

    def assertRefused(self, options, message):
        output, success = first.run(
            f"{target.ocre} -H {target.remote_address} {options} ps")
        self.assertFalse(success)
        address = target.remote_address
        self.assertIn(f"The daemon at '{address}' {message}\n", output)

    @needs("remote_key")
    def test_wrong_keys(self):
        name, _ = target.remote_key
        other = secrets.token_hex(32)
        for key in ((name, other), ("nobody", other), ("other", other), ("n" * 64, other)):
            with self.subTest(key[0]):
                self.assertRefused(
                    f"-K {target.write_key('wrong', key)}", "has another key")
        output, success = first.run(
            f"{target.ocre} -H {target.remote_address} --allow-tcp-without-key ps")
        self.assertFalse(success)
        self.assertIn(": The daemon needs a key\n", output)
        # The ones with the right key do not notice anything
        self.ok("ocre ps")

    @needs("remote_key")
    def test_removed_key(self):
        # Without a restart. The ones that are already connected stay.
        second.start_command("ocre run -n c cli out ready wait")
        second.expect("ready\n")
        new = ("new", secrets.token_hex(32))
        self.addCleanup(target.write_device_keys, target.remote_key)
        target.write_device_keys(new)
        options = target.options.split(" -K ")[1]
        self.assertRefused(f"-K {options}", "has another key")
        path = target.write_key("new", new)
        output, success = first.run(
            f"{target.ocre} -H {target.remote_address} -K {path} kill c")
        self.assertTrue(success, output)
        second.finish_command()

    def test_without_encryption_here(self):
        if target.remote_key:
            self.skipTest("This daemon uses encryption")
        with tempfile.TemporaryDirectory() as directory:
            path = targets.write_key_file(os.path.join(
                directory, "key"), ("test", secrets.token_hex(32)))
            self.assertRefused(f"-K {path}", "does not use a key")

    def test_other_protocols(self):
        # The connection is closed at once, and not after a time
        for data in (b"GET / HTTP/1.1\r\nHost: x\r\n\r\n", b"\0" * 100, b"\x16\x03\x01\xff\xff" + b"x" * 5000,
                     secrets.token_bytes(1000), b"ocre 1 nothing\n\n"):
            with self.subTest(data[:10]):
                client = self.connect()
                started = time.monotonic()
                with contextlib.suppress(ConnectionError):
                    client.sendall(data)
                    client.shutdown(socket.SHUT_WR)
                    while client.recv(1000):
                        pass
                self.assertLess(time.monotonic() - started, 4)
        self.ok("ocre ps")

    def test_silent_client(self):
        # It only disturbs itself, and has to leave
        started = time.monotonic()
        silent = self.connect()
        slow = self.connect()
        slow.sendall(b"\x16" if target.remote_key else b"o")
        self.ok("ocre ps")
        for client in (silent, slow):
            with contextlib.suppress(ConnectionError):
                self.assertEqual(b"", client.recv(1))
        elapsed = time.monotonic() - started
        limit = 5 if target.remote_key else 10
        self.assertGreater(elapsed, limit - 1)
        self.assertLess(elapsed, limit + 3)

    def connect_with_key(self):
        """A connection that knows the key, if there is one"""
        if not target.remote_key:
            client = self.connect()
            return Connection(client.sendall, lambda: client.recv(1000), client)
        name, key = target.remote_key
        client = subprocess.Popen(
            ("openssl", "s_client", "-quiet", "-tls1_3", "-connect", target.remote_address.removeprefix("tcp://"),
             "-psk_identity", name, "-psk", key),
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, bufsize=0)

        def close():
            client.kill()
            client.communicate()

        def receive():
            ready, _, _ = select_module.select([client.stdout], [], [], 20)
            self.assertTrue(ready, "There is no answer")
            return client.stdout.read(1000)

        self.addCleanup(close)
        return Connection(client.stdin.write, receive, client.stdout)

    def ask(self, connection, request):
        """Send a request, and wait for the answer. The connection stays open."""
        connection.send(request)
        answer = b""
        while not answer.endswith(b"\n\n"):
            data = connection.receive()
            self.assertTrue(data, answer)
            answer += data
        return answer

    def test_several_requests(self):
        # The time between two requests is longer than the limit for a client that sends a part of one
        self.ok("ocre create -n c cli")
        connection = self.connect_with_key()
        for _ in range(2):
            self.assertTrue(self.ask(
                connection, b"ocre 1 info\n\n").startswith(b"ocre 1 ok\nversion="))
        first.wait(11)
        self.assertIn(b"\nid=c\n", self.ask(connection,
                      b"ocre 1 containers\n\n"))
        self.assertEqual(b"ocre 1 ok\n\n", self.ask(
            connection, b"ocre 1 remove\nid=c\n\n"))
        # Our client closes the connection after this. If another one does not, the daemon has to do it.
        self.assertTrue(self.ask(connection, b"ocre 1 nothing\n\n").startswith(
            b"ocre 1 error unknown_request\n"))
        self.assertEqual(b"", connection.receive())

    def test_connection_without_a_request(self):
        # It takes a place, and has to give it back if somebody else needs it
        count = min(target.remote_places, 4)
        connections = []
        for _ in range(count):
            # At once, because a client that sends nothing after it has connected has to leave
            connections.append(self.connect_with_key())
            self.ask(connections[-1], b"ocre 1 info\n\n")
        # These are the last ones, because they only have a few seconds for their first request
        others = [self.connect()
                  for _ in range(target.remote_places - count)]
        self.assertIn("ID", self.ok("ocre ps"))
        # Two of them have to go if the last command before this test still had its place. And the first one is the one
        # that did nothing for the longest time, but this begins when the process of its request has ended, which the
        # test does not see. So test_idle_clients_make_place checks the order.
        closed, _, _ = select_module.select(
            [connection.file for connection in connections], [], [], 20)
        self.assertTrue(closed, "Nobody has given a place back")
        for connection in connections:
            if connection.file in closed:
                self.assertEqual(b"ocre 1 error closing\n\n",
                                 self.ask(connection, b""))
                self.assertEqual(b"", connection.receive())
                continue
            # The second one can have to go a moment later. Then nobody reads this request.
            with contextlib.suppress(ConnectionError):
                connection.send(b"ocre 1 info\n\n")
            self.assertRegex(self.ask(connection, b""),
                             rb"^ocre 1 (ok\n|error closing\n)")
        del others

    def test_connection_that_does_not_receive(self):
        # Its request has ended, but the client does not take the output. So it cannot give its place back, and somebody
        # else has to do it.
        if target.remote_places < 2:
            self.skipTest("There is only one place")
        self.ok("ocre run -d -n c cli out hello")
        self.ok("ocre wait c")
        connections = [self.connect_with_key() for _ in range(2)]
        connections[0].send(b"ocre 1 logs\nid=c\nstreams=inside\n\n")
        answer = b""
        while b"\n\n" not in answer:
            data = connections[0].receive()
            self.assertTrue(data, answer)
            answer += data
        self.assertTrue(answer.startswith(b"ocre 1 ok\n\n"), answer)
        self.ask(connections[1], b"ocre 1 info\n\n")
        others = [self.connect()
                  for _ in range(target.remote_places - len(connections))]
        started = time.monotonic()
        self.ok("ocre ps")
        # Before the others have to leave, because they do not send anything
        self.assertLess(time.monotonic() - started, 4)
        self.assertEqual(b"ocre 1 error closing\n\n",
                         self.ask(connections[1], b""))
        del others
        # Without the output, the next test could find its place still taken for a moment. After the answer, there can be
        # "closing", because the daemon has asked this client too.
        connections[0].send(b"more 1 100\nmore 2 100\n")
        while answer.count(b"ocre 1 ok\n\n") < 2:
            data = connections[0].receive()
            self.assertTrue(data, answer)
            answer += data
        self.assertIn(b"hello\n", answer)

    def test_requests_while_others_wait(self):
        # Each request has a place, also if all the others are taken, and the last request was only a moment ago
        self.ok("ocre run -d -n c cli wait")
        waiting = [self.connect_with_key()
                   for _ in range(min(target.remote_places, 4) - 1)]
        for client in waiting:
            client.send(b"ocre 1 wait\nid=c\n\n")
        connection = self.connect_with_key()
        for _ in range(20):
            answer = self.ask(connection, b"ocre 1 info\n\n")
            self.assertTrue(answer.startswith(b"ocre 1 ok\n"), answer)
        self.assertEqual(b"ocre 1 ok\n\n", self.ask(
            connection, b"ocre 1 kill\nid=c\nwait=1\n\n"))
        for client in waiting:
            self.assertTrue(self.ask(client, b"").startswith(b"ocre 1 ok\n"))

    @needs("remote_key")
    def test_removed_key_of_a_connected_client(self):
        connection = self.connect_with_key()
        self.ask(connection, b"ocre 1 info\n\n")
        self.addCleanup(target.write_device_keys, target.remote_key)
        target.write_device_keys(("new", secrets.token_hex(32)))
        self.assertEqual(b"ocre 1 error closing\n\n",
                         self.ask(connection, b"ocre 1 info\n\n"))
        self.assertEqual(b"", connection.receive())

    def test_all_places(self):
        # Then the others in the network have to wait, but not the ones on the device
        clients = [self.connect() for _ in range(target.remote_places)]
        second.start_command("ocre ps")
        output, success = target.run_without_network(first, "ocre ps")
        self.assertTrue(success, output)
        for client in clients:
            client.close()
        self.assertTrue(second.finish_command()[1])

    @needs("can_cut_network")
    def test_lost_network(self):
        # One is silent, and the other one always sends something. The system notices both in another way.
        self.ok("ocre run -d -n b cli tick")
        second.start_command("ocre run -n c cli out ready wait")
        second.expect("ready\n")
        third = target.open_terminal()
        self.addCleanup(third.close)
        third.start_command("ocre logs -f b")
        third.expect("tick ")
        with target.cut_network():
            started = time.monotonic()
            for terminal in (second, third):
                output, success = terminal.finish_command(60)
                self.assertFalse(success)
                self.assertIn("Lost the connection to", output)
                self.assertIn(target.remote_address, output)
            self.assertGreater(time.monotonic() - started, 20)
            # The other side does not need longer
            for _ in range(100):
                output, _ = target.run_without_network(first, "ocre ps")
                if "c\tSTOPPED" in output:
                    break
                first.wait(0.2)
            self.assertIn("c\tSTOPPED", output)
            self.assertIn("b\tRUNNING", output)
        self.ok("ocre kill b")

    @needs("can_leave_network")
    def test_device_without_network(self):
        # For example, somebody restarts the router
        port = target.choose_port()
        self.ok(f"ocre run -d -n server -D /s=tcp_server,port={port} "
                "cli open /s out ready serve /s 1 serve /s 1 wait")
        self.wait_until_ready("server")
        self.ok("ocre run -d -n alone cli tick")
        second.start_command("ocre run -n c cli out ready wait")
        second.expect("ready\n")

        def talk():
            with socket.create_connection((target.address, port), 20) as client:
                # On Zephyr, shutdown() would end both directions
                client.sendall(b"hello\n")
                self.assertEqual(b"hello\n", receive_bytes(client, 6))

        talk()
        with target.leave_network():
            # Its client is gone, as if somebody had closed the terminal. The others do not need the network.
            for _ in range(120):
                output, _ = target.run_without_network(first, "ocre ps")
                if "c\tSTOPPED" in output:
                    break
                first.wait(0.5)
            self.assertIn("c\tSTOPPED", output)
            self.assertIn("alone\tRUNNING", output)
            self.assertIn("server\tRUNNING", output)
        # The board is back with the same address, and nobody has started anything again
        talk()
        self.assertStatus("RUNNING", "alone")
        self.ok("ocre kill alone")
        # It cannot know more than that the connection was lost
        second.type(CTRL_C)
        self.assertFalse(second.finish_command(60)[1])

    @needs("can_signal_processes")
    def test_stopped_client(self):
        # With Ctrl-Z, it does not read anymore, but it is still there. The container has more output than what fits
        # anywhere, and must not be killed after the time of test_lost_network.
        second.start_command("ocre run -n c cli repeat 999999")
        second.expect("line 000001\n")
        second.type("\x1a")
        second.expect(second.prompt)
        first.wait(35)
        output, _ = target.run_without_network(first, "ocre ps")
        self.assertIn("c\tRUNNING", output)
        self.ok("ocre kill c")
        second.type("fg\r")
        second.expect(second.prompt)

    @needs("has_redirection")
    def test_long_output(self):
        # More than what fits anywhere in between, so the container has to wait
        slow = target.group(first, "sleep 2", "cat")
        self.assertEqual("".join(f"line {i:06}\n" for i in range(1, 20001)), self.ok(
            f"ocre run --rm cli repeat 20000 | {slow}", timeout=60))

    @needs("remote_key")
    @needs("can_signal_processes")
    def test_key_is_secret(self):
        # A container could have an error that shows its memory, and everybody can see the arguments of a program
        self.ok("ocre run -d -n c cli wait")
        second.start_command("ocre run -n d cli out ready wait")
        second.expect("ready\n")
        digits = target.remote_key[1]
        secret = (bytes.fromhex(digits), digits.encode())
        # Only the process that has the connection to a client knows it. The search has to find it there, or it proves
        # nothing.
        found = {}
        for process in target.processes():
            # One of an earlier command can end now
            with contextlib.suppress(FileNotFoundError, ProcessLookupError):
                with open(f"/proc/{process}/cmdline", "rb") as f:
                    self.assertNotIn(secret[1], f.read())
                found[process] = self.has_in_memory(process, secret)
        checked = target.supervisors() | target.container_processes()
        self.assertEqual(4, len(checked))
        self.assertEqual(
            [], [process for process in checked if found[process]])
        self.assertFalse(found[target.process.pid])
        self.assertTrue(any(found.values()))
        self.ok("ocre kill d")
        second.finish_command()

    def has_in_memory(self, process, texts):
        with open(f"/proc/{process}/maps", encoding="utf-8") as maps, open(f"/proc/{process}/mem", "rb", 0) as memory:
            for line in maps:
                addresses, permissions = line.split()[:2]
                start, end = (int(address, 16)
                              for address in addresses.split("-"))
                # The sanitizers reserve a lot that nobody can read
                if permissions[0] != "r" or permissions[1] != "w" or end - start > 1 << 30:
                    continue
                with contextlib.suppress(OSError, OverflowError):
                    memory.seek(start)
                    data = memory.read(end - start)
                    if any(text in data for text in texts):
                        return True
        return False


class Stop(TestCase):
    @needs("has_two_terminals")
    def test_only_the_current_run(self):
        self.ok("ocre run -d -n c cli on-stop ignore out ready wait")
        self.wait_until_ready()
        second.start_command("ocre stop -t 4 c")
        first.wait(1)
        # Somebody else is faster, and starts it again before "ocre stop" could look
        self.ok("ocre kill c")
        self.ok("ocre start c")
        self.assertEqual(("c\n", True), second.finish_command())
        first.wait(4)
        self.assertStatus("RUNNING", "c")

    def test_handler(self):
        # It can finish its work, and choose the exit code
        for command in ("wait", "tick", "cat"):
            with self.subTest(command):
                options = "-i" if command == "cat" else ""
                first.run("ocre rm c")
                self.ok(f"ocre run -d {options} -n c cli "
                        f"on-stop continue out ready {command} out goodbye exit 3")
                self.wait_until_ready()
                self.assertEqual("c\n", self.ok("ocre stop c"))
                self.assertStatus("STOPPED", "c")
                self.assertEqual("3\n", self.ok("ocre wait c"))
                output = self.ok("ocre logs c")
                self.assertTrue(output.startswith("ready\n"), output)
                self.assertTrue(output.endswith("stopping\ngoodbye\n"), output)

    def test_no_handler(self):
        self.ok("ocre run -d -n c cli wait")
        self.assertEqual("c\n", self.ok("ocre container stop c"))
        self.assertEqual("143\n", self.ok("ocre wait c"))
        self.refuses(
            "ocre stop c", "Failed to stop container: Container 'c' is not running")
        # The next time, it is not stopped
        self.ok("ocre start c")
        self.assertStatus("RUNNING", "c")

    def test_kill_does_not_ask(self):
        self.ok("ocre run -d -n c cli on-stop continue out ready wait out goodbye")
        self.wait_until_ready()
        self.ok("ocre kill c")
        self.assertEqual("137\n", self.ok("ocre wait c"))
        self.assertEqual("ready\n", self.ok("ocre logs c"))

    def test_error_in_handler(self):
        # This is not the same as a program without a handler
        self.ok("ocre run -d -n c cli on-stop memory out ready wait")
        self.wait_until_ready()
        self.ok("ocre stop c")
        self.assertEqual("134\n", self.ok("ocre wait c"))

    def test_error_after_handler(self):
        # The handler has worked. What goes wrong after it is an error, as at any other time.
        self.ok(
            "ocre run -d -n c cli on-stop continue out ready wait trap")
        self.wait_until_ready()
        self.ok("ocre stop c")
        self.assertEqual("134\n", self.ok("ocre wait c"))
        self.assertTrue(self.ok("ocre logs c").startswith("ready\nstopping\n"))

    @needs("has_network")
    @needs("has_wasi_sdk")
    def test_documentation(self):
        # The program and the command are the ones of the documentation. They use the signals of the C library.
        text = (
            ROOT / "docs/containers/WritingContainers.md").read_text(encoding="utf-8")
        section = text.split("\n## Stop\n")[1].split("\n## ")[0]
        program = section.split("```c\n")[1].split("```")[0]
        command = section.split("```sh\n")[1].split("```")[0]
        handler = "signal(SIGTERM, handle_signal);"
        self.assertIn(handler, program)
        for source, status, end in ((program, "0\n", "the end\n"),
                                    (program.replace(handler, ""), "143\n",
                                     "Program received termination signal: Terminated\n")):
            with self.subTest(status=status), tempfile.TemporaryDirectory() as directory:
                with open(os.path.join(directory, "stop.c"), "w", encoding="utf-8") as f:
                    f.write(source)
                subprocess.run(command, shell=True, check=True, cwd=directory)
                with open(os.path.join(directory, "stop.wasm"), "rb") as f:
                    images["stop.tar"] = make_image("stop", f.read())
                self.ok(f"ocre load {server.url('stop.tar')}")
                self.ok("ocre run -d -n c stop")
                first.wait(2)
                self.ok("ocre stop c")
                self.assertEqual(status, self.ok("ocre wait c"))
                output = self.ok("ocre logs c")
                self.assertEqual(end, output.replace("working\n", ""))
                self.ok("ocre rm c")
                self.ok("ocre image rm stop")

    @needs("has_network")
    @needs("has_preemption")
    def test_without_raise(self):
        # A program that does not have the function for it, and never calls the system
        self.ok(f"ocre load {server.url('loop.tar')}")
        self.ok("ocre run -d -n c loop")
        self.ok("ocre stop c")
        self.assertEqual("143\n", self.ok("ocre wait c"))
        self.ok("ocre rm c")
        self.ok("ocre image rm loop")

    def test_too_long(self):
        commands = ["on-stop ignore out ready wait"]
        if target.has_preemption:
            commands.append("on-stop continue out ready busy")
        for command in commands:
            with self.subTest(command):
                first.run("ocre rm c")
                self.ok(f"ocre run -d -n c cli {command}")
                self.wait_until_ready()
                self.ok("ocre stop -t 1 c")
                self.assertEqual("137\n", self.ok("ocre wait c"))

    def test_paused(self):
        # It continues, so that it can finish its work
        for command in ("wait", "tick", "cat"):
            with self.subTest(command):
                options = "-i" if command == "cat" else ""
                first.run("ocre rm c")
                self.ok(f"ocre run -d {options} -n c cli "
                        f"on-stop continue out ready {command} out goodbye exit 4")
                self.wait_until_ready()
                self.ok("ocre pause c")
                self.ok("ocre stop c")
                self.assertEqual("4\n", self.ok("ocre wait c"))
                output = self.ok("ocre logs c")
                self.assertTrue(output.endswith("stopping\ngoodbye\n"), output)

    @needs("has_two_terminals")
    def test_paused_while_it_stops(self):
        # To finish its work, it needs a message
        self.ok("ocre run -d -n c -D /go=messages,topic=go cli open /go "
                "on-stop continue out ready wait next /go 1 exit 3")
        self.wait_until_ready()
        second.start_command("ocre stop -t 60 c")
        self.wait_for_log("c", "ready\nstopping\n")
        self.ok("ocre pause c")
        self.ok("ocre run --rm -D /go=messages,topic=go cli write /go now")
        # Whoever wants it to end does not have to know that it is paused. It does not get the signal again.
        self.ok("ocre stop -t 20 c")
        self.assertEqual("3\n", self.ok("ocre wait c"))
        self.assertEqual("ready\nstopping\nnow\n", self.ok("ocre logs c"))
        self.assertTrue(second.finish_command()[1])

    def test_restart_policy(self):
        self.ok("ocre run -d -n c --restart always cli out again wait")
        self.ok("ocre stop c")
        first.wait(1)
        self.assertStatus("STOPPED", "c")
        self.assertEqual("again\n", self.ok("ocre logs c"))
        # While it waits to start again
        self.ok("ocre rm c")
        self.ok("ocre run -d -n c --restart always cli out again")
        first.wait(1)
        self.ok("ocre stop c")
        self.assertStatus("STOPPED", "c")
        count = self.ok("ocre logs c").count("again")
        first.wait(2)
        self.assertEqual(count, self.ok("ocre logs c").count("again"))

    def check_signal(self, get_processes):
        """The system sends SIGTERM to processes. This is not the same as "ocre stop", but the containers do not see it."""
        self.ok("ocre run -d -n clean cli "
                "on-stop continue out ready wait out goodbye exit 3")
        self.ok("ocre run -d -n paused --restart always cli "
                "on-stop continue out ready wait out goodbye exit 4")
        self.ok(
            "ocre run -d -n slow cli on-stop ignore out ready wait")
        self.ok("ocre run -d -n default cli out ready wait")
        for name in ("clean", "paused", "slow", "default"):
            self.wait_until_ready(name)
        self.ok("ocre pause paused")
        # On a busy computer, it can take some seconds to find them
        processes = get_processes()
        start = time.monotonic()
        target.send_signal(signal.SIGTERM, processes)
        for name, status in (("clean", "3\n"), ("paused", "4\n"), ("default", "143\n")):
            self.assertEqual(status, self.ok(f"ocre wait {name}"))
        self.assertLess(time.monotonic() - start, 5)
        # The handler runs only once, although the process of the container can also get the signal
        for name in ("clean", "paused"):
            self.assertEqual("ready\nstopping\ngoodbye\n",
                             self.ok(f"ocre logs {name}"))
        # Nobody asks for this, so there is a time limit
        self.assertEqual("137\n", self.ok("ocre wait slow"))
        self.assertGreater(time.monotonic() - start, 9)
        self.assertLess(time.monotonic() - start, 15)
        self.assertEqual({"STOPPED"}, {
            status for status, _ in self.containers().values()})

    @needs("can_signal_processes")
    def test_signal_to_supervisor(self):
        def supervisors():
            processes = target.supervisors()
            self.assertEqual(4, len(processes))
            return processes
        self.check_signal(supervisors)

    @needs("can_signal_processes")
    def test_signal_to_process(self):
        # The supervisor does not know who wanted this, so the restart policy counts
        for policy, runs in (("no", 1), ("always", 2)):
            with self.subTest(policy):
                self.ok(f"ocre run -d -n c --restart {policy} cli "
                        "on-stop continue out ready wait exit 3")
                self.wait_until_ready()
                target.send_signal(
                    signal.SIGTERM, target.container_processes())
                for _ in range(50):
                    if self.ok("ocre logs c").count("ready\n") == runs:
                        break
                    first.wait(0.1)
                if policy == "no":
                    self.assertEqual("3\n", self.ok("ocre wait c"))
                else:
                    self.assertStatus("RUNNING", "c")
                self.assertEqual("ready\nstopping\n" + "ready\n" * (runs - 1),
                                 self.ok("ocre logs c"))
                first.run("ocre kill c")
                self.ok("ocre rm c")

    @needs("can_signal_processes")
    def test_signal_to_all(self):
        # As when the system shuts down, but the daemon continues, to be able to see the result
        self.check_signal(lambda: target.processes().keys() - target.daemons())

    def test_automatic_removal(self):
        self.ok("ocre run -d --rm -n c cli wait")
        self.assertEqual("c\n", self.ok("ocre stop c"))
        self.assertEqual({}, self.containers())

    @needs("has_two_terminals")
    def test_not_detached(self):
        # Somebody still waits for it in another terminal
        second.start_command(
            "ocre run -n c cli on-stop continue out ready wait out goodbye exit 3")
        second.expect("ready\n")
        start = time.monotonic()
        self.assertEqual("c\n", self.ok("ocre stop c"))
        self.assertLess(time.monotonic() - start, 5)
        self.assertEqual("stopping\ngoodbye\n", second.finish_command()[0])
        self.assertEqual(3, second.status)
        self.assertEqual("3\n", self.ok("ocre wait c"))
        self.assertEqual("ready\nstopping\ngoodbye\n", self.ok("ocre logs c"))

    def test_wrong_arguments(self):
        for options in ("-t c", "-t x c", "-t -1 c", "-x c"):
            with self.subTest(options):
                self.fails(f"ocre stop {options}", "Usage: ")


class Pause(TestCase):
    def test_pause(self):
        self.ok("ocre run -d -n c cli tick")
        self.refuses("ocre unpause c",
                     "Failed to unpause container: Container 'c' is not paused")
        for _ in range(2):
            self.assertEqual("c\n", self.ok("ocre pause c"))
            self.assertStatus("PAUSED", "c")
            self.refuses(
                "ocre pause c", "Failed to pause container: Container 'c' is not running")
            self.refuses("ocre start c",
                         "Failed to start container: Container 'c' is paused")
            self.refuses(
                "ocre rm c", "Failed to remove container: Container 'c' is paused")
            first.wait(0.3)
            before = self.ok("ocre logs c")
            first.wait(1)
            self.assertEqual(before, self.ok("ocre logs c"))
            self.assertEqual("c\n", self.ok("ocre container unpause c"))
            self.assertStatus("RUNNING", "c")
            first.wait(1)
            # It continues where it was
            after = self.ok("ocre logs c")
            self.assertTrue(after.startswith(before))
            self.assertGreater(len(after), len(before))

    @needs("has_preemption")
    def test_without_calls(self):
        # It never waits, and does not call the system. The other one shows that the processor is free.
        self.ok("ocre run -d -n c cli out ready busy")
        self.wait_until_ready()
        for _ in range(2):
            self.ok("ocre pause c")
            self.assertStatus("PAUSED", "c")
            self.assertEqual("hello\n", self.ok(
                "ocre run --rm cli out hello"))
            self.ok("ocre unpause c")
            self.assertStatus("RUNNING", "c")
        self.ok("ocre pause c")
        self.ok("ocre kill c")
        self.assertEqual("137\n", self.ok("ocre wait c"))

    def test_kill_while_paused(self):
        for command in ("wait", "tick"):
            with self.subTest(command):
                self.ok(f"ocre run -d -n c cli {command}")
                self.ok("ocre pause c")
                first.wait(0.3)
                before = self.ok("ocre logs c")
                self.ok("ocre kill c")
                self.assertEqual("137\n", self.ok("ocre wait c"))
                self.assertStatus("STOPPED", "c")
                # It did not continue before
                self.assertEqual(before, self.ok("ocre logs c"))
                # The next time, it is not paused anymore
                self.ok("ocre start c")
                self.assertStatus("RUNNING", "c")
                self.refuses(
                    "ocre unpause c", "Failed to unpause container: Container 'c' is not paused")
                self.ok("ocre kill c")
                self.ok("ocre rm c")

    def test_kill_with_restart_policy(self):
        self.ok("ocre run -d -n c --restart always cli wait")
        self.ok("ocre pause c")
        self.ok("ocre kill c")
        first.wait(1)
        self.assertStatus("STOPPED", "c")

    def test_not_running(self):
        self.ok("ocre create -n c cli")
        not_running = "Failed to pause container: Container 'c' is not running"
        self.refuses("ocre pause c", not_running)
        self.refuses("ocre unpause c",
                     "Failed to unpause container: Container 'c' is not paused")
        self.ok("ocre start c")
        self.refuses("ocre pause c", not_running)

    @needs("has_two_terminals")
    def test_not_detached(self):
        # Somebody still waits for it in another terminal
        second.start_command("ocre run -n c cli tick")
        second.expect("tick 002\n")
        self.assertEqual("c\n", self.ok("ocre pause c"))
        self.assertStatus("PAUSED", "c")
        second.wait(0.3)
        before = second.screen
        second.wait(1)
        self.assertEqual(before, second.screen)
        self.assertEqual("c\n", self.ok("ocre unpause c"))
        second.expect("tick ")
        second.expect("tick ")
        self.ok("ocre kill c")
        second.finish_command()
        self.assertEqual(137, second.status)
        self.assertEqual("137\n", self.ok("ocre wait c"))


class Volumes(TestCase):
    def test_life(self):
        self.assertEqual([], self.volumes())
        self.ok("ocre run -n c -v data:/data cli write /data/a.txt hello")
        self.assertEqual(["data"], self.volumes())
        # It is still there without the container
        self.ok("ocre rm c")
        self.assertEqual(["data"], self.volumes())
        self.assertEqual("hello\n", self.ok(
            "ocre run --rm -v data:/other cli read /other/a.txt"))
        self.ok("ocre volume rm data")
        self.assertEqual([], self.volumes())
        # The next one with this name is new
        self.assertEqual(("", "104\n"), self.run_and_wait(
            "-v data:/data cli read /data/a.txt"))

    def test_several(self):
        # The shell of Zephyr accepts at most 20 arguments
        options = "-v one:/one -v two:/dir/two"
        self.ok(f"ocre create -n c {options} cli "
                "write /one/a.txt 1 write /dir/two/a.txt 2")
        # They are created together with the container
        self.assertEqual(["one", "two"], self.volumes())
        self.ok("ocre start c")
        # Also together with its own files
        self.assertEqual("1\n2\n3\n", self.ok(
            f"ocre run --rm {options} -k filesystem cli "
            "read /one/a.txt read /dir/two/a.txt write /a.txt 3 read /a.txt"))
        self.ok("ocre rm c")
        self.ok("ocre volume rm one")
        self.assertEqual("2\n", self.ok(
            "ocre run --rm -v two:/data cli read /data/a.txt"))

    def test_used(self):
        message = "Failed to remove volume: Volume 'data' is used by container 'c'"
        self.ok(
            "ocre run -d -n c -v data:/data cli write /data/a.txt hello out ready wait")
        # In the flash of a board, it takes a moment until the file is there
        self.wait_until_ready()
        self.refuses("ocre volume rm data", message)
        # It could be started again
        self.ok("ocre kill c")
        self.refuses("ocre volume rm data", message)
        # Nothing was removed
        self.assertEqual("hello\n", self.ok(
            "ocre run --rm -v data:/data cli read /data/a.txt"))
        self.ok("ocre rm c")
        self.ok("ocre volume rm data")
        self.assertEqual([], self.volumes())

    def test_shared(self):
        # The first one still runs, and has its files open
        self.ok("ocre run -d -n c -v data:/data cli write /data/a.txt hello wait")
        for _ in range(50):
            output, _ = first.run(
                "ocre run --rm -v data:/data cli read /data/a.txt")
            if output == "hello\n":
                break
            first.wait(0.1)
        else:
            self.fail("The other container does not see the file")
        self.assertStatus("RUNNING", "c")


class Network(TestCase):
    """Containers with the networking capability"""

    @needs("has_network")
    def test_client(self):
        lines = []

        class Handler(socketserver.StreamRequestHandler):
            def handle(self):
                line = self.rfile.readline()
                lines.append(line)
                self.wfile.write(b"The server got: " + line)

        self.pull("network")
        with serve(Handler) as port:
            arguments = f"network connect {target.server} {port} hello"
            self.assertEqual(("The server got: hello\n", "0\n"),
                             self.run_and_wait(f"-k networking {arguments}"))
            self.assertEqual([b"hello\n"], lines)
            # Without the capability, the error is EACCES
            self.assertEqual(("", "2\n"), self.run_and_wait(arguments))
            self.assertEqual(("", "2\n"), self.run_and_wait(
                f"-k filesystem {arguments}"))
            self.assertEqual([b"hello\n"], lines)

    def exchange(self, client, text):
        client.sendall(text)
        self.assertEqual(text, receive_bytes(client, len(text)))

    @needs("has_network")
    def test_server(self):
        self.pull("network")
        port = target.choose_port()
        self.assertEqual(("", "2\n"), self.run_and_wait(
            f"network listen {port} 3"))
        self.ok(
            f"ocre run -d -n c -k networking network listen {port} 3")
        self.wait_until_ready()
        for text in (b"one\n", b"two\n" * 1000):
            with socket.create_connection((target.address, port), 10) as client:
                self.exchange(client, text)
                self.exchange(client, text)
        with socket.create_connection((target.address, port), 10) as client:
            self.exchange(client, b"before\n")
            self.ok("ocre pause c")
            client.sendall(b"during\n")
            client.settimeout(1)
            with self.assertRaises(socket.timeout):
                client.recv(4096)
            # It waited for this the whole time, and gets what arrived in the meantime
            self.ok("ocre unpause c")
            client.settimeout(10)
            self.assertEqual(b"during\n", receive_bytes(client, 7))
            self.exchange(client, b"after\n")
        self.assertEqual("0\n", self.ok("ocre wait c"))

    @needs("has_network")
    def test_end_without_clients(self):
        self.pull("network")
        for command, status in (("kill", "137\n"), ("stop", "143\n")):
            with self.subTest(command):
                self.ok("ocre run -d -n c -k networking network "
                        f"listen {target.choose_port()} 1")
                self.wait_until_ready()
                self.ok(f"ocre {command} c")
                self.assertEqual(status, self.ok("ocre wait c"))
                self.ok("ocre rm c")

    @needs("has_network")
    def test_virtual_files(self):
        # The capability is also a short form of -D /net=net
        address = f"{target.server}:{server.port}"
        self.assertEqual("tcp\ntcp-listen\nudp\nudp-listen\ndns\nsockets\n", self.ok(
            "ocre run --rm -k networking cli ls /net"))
        for options in ("-k networking", "-D /net=net"):
            with self.subTest(options):
                self.assertEqual("This is not WebAssembly\nend\n", self.ok(
                    f"ocre run --rm {options} cli talk /net/tcp/{address} 'GET /text.txt' out '' out end"))
        self.assertEqual(("", "104\n"), self.run_and_wait(
            f"cli connect /net/tcp/{address}"))
        self.refuses("ocre create -k networking -D /net=null cli",
                     "Failed to create container: There are two devices in '/net'")

    @needs("has_network")
    def test_limits(self):
        # Each option allows one thing, and nothing else
        port = target.choose_port()
        address = f"{target.server}:{server.port}"
        connect, listen = f"/net/tcp/{address}", f"/net/tcp-listen/{port}"
        for options, names, possible, others in (
                ("connect", "tcp\ndns\nsockets\n", connect, (listen,)),
                ("listen", "tcp-listen\nsockets\n", listen, (connect,)),
                (f"listen={port}", "tcp-listen\nsockets\n", listen,
                 (connect, "/net/tcp-listen/0", f"/net/tcp-listen/{port + 1}")),
                ("connect,listen", "tcp\ntcp-listen\ndns\nsockets\n", connect, ())):
            with self.subTest(options):
                device = f"-D /net=net,{options}"
                self.assertEqual(f"{names}ok\n", self.ok(
                    f"ocre run --rm {device} cli ls /net connect {possible} out ok"))
                for path in others:
                    self.assertEqual(("", "104\n"), self.run_and_wait(
                        f"{device} cli connect {path}"))
        for options, message in (
                ("connect=example.com", "The option 'connect' cannot have a value"),
                ("listen=0", "Invalid value for the option 'listen': '0'"),
                ("port=80", "The driver 'net' does not have the option 'port'")):
            with self.subTest(options):
                self.refuses(f"ocre create -D /net=net,{options} cli",
                             f"Failed to create container: {message}")
        self.refuses("ocre create -D /tcp=tcp_client cli",
                     "Failed to create container: The options dst=HOST and port=PORT are needed. If the container has "
                     "to choose the server, use the driver 'net' with the option 'connect'")

    @needs("has_network")
    def test_addresses(self):
        run = "ocre run --rm -k networking cli"
        self.assertEqual("192.0.2.1\n", self.ok(
            f"{run} read /net/dns/192.0.2.1"))
        # A connection knows both sides. It is the first file that needs a socket.
        address = f"{target.server}:{server.port}"
        output = self.ok(
            f"{run} open /net/tcp/{address} ls /net/sockets read /net/sockets/1")
        self.assertRegex(
            output, r"^1\nstate connected\nlocal [\d.]+:\d+\nremote " + re.escape(address) + r"\n$")

    @needs("has_network")
    @needs("knows_localhost")
    def test_localhost(self):
        output = self.ok(
            "ocre run --rm -k networking cli read /net/dns/localhost")
        self.assertLessEqual(set(output.splitlines()), {"127.0.0.1", "[::1]"})
        self.assertTrue(output)

    @needs("can_change_name_server")
    def test_names(self):
        with serve(NameServer, socketserver.ThreadingUDPServer) as port, target.name_server(port):
            self.assertEqual("192.0.2.1\n", self.ok(
                "ocre run --rm -k networking cli read /net/dns/one.test"))
            for name in ("empty.test", "other.test"):
                with self.subTest(name):
                    self.assertEqual(("", "104\n"), self.run_and_wait(
                        f"-k networking cli read /net/dns/{name}"))

    @needs("has_network")
    def test_sockets_and_files(self):
        # The program checks that one is never taken for the other
        self.pull("sockets")
        self.assertEqual(("", "0\n"), self.run_and_wait(
            "-k networking -k filesystem sockets"))


@needs("has_network")
class TcpServer(TestCase):
    """Containers that accept connections, with the drivers of the virtual files"""

    def setUp(self):
        super().setUp()
        self.port = target.choose_port()
        self.device = f"-D /s=tcp_server,port={self.port}"

    def start(self, name, commands):
        self.ok(f"ocre run -d -n {name} {self.device} cli {commands}")
        self.wait_until_ready(name)

    def connect(self):
        client = socket.create_connection((target.address, self.port), 10)
        self.addCleanup(client.close)
        return client

    def receive(self, client):
        """Until the server ends the connection"""
        data = b""
        while part := client.recv(4096):
            data += part
        return data.decode()

    def test_several_clients(self):
        # The server has both connections at the same time, and answers the last one first
        self.start("server", "open /s out ready serve /s 2")
        one, two = self.connect(), self.connect()
        one.sendall(b"one\n")
        two.sendall(b"two\n")
        self.assertEqual("two\n", self.receive(two))
        self.assertEqual("one\n", self.receive(one))
        self.assertEqual("0\n", self.ok("ocre wait server"))

    def test_waits_for_clients(self):
        # Without a client, a server waits, and does not ask again and again
        self.ok(f"ocre run -d -n server {self.device} "
                "cli open /s watch /s 500 watch /s 60000 accept /s x")
        self.wait_for_log("server", "nothing\n")
        self.assertEqual("", self.receive(self.connect()))
        self.assertEqual("0\n", self.ok("ocre wait server"))
        self.assertEqual("nothing\nreadable\n", self.ok("ocre logs server"))

    def test_net(self):
        self.device = f"-D /net=net,listen={self.port}"
        path = f"/net/tcp-listen/{self.port}"
        self.start(
            "server", f"open {path} out ready accept {path} x put x hello read /net/sockets/2")
        client = self.connect()
        self.assertEqual("hello\n", self.receive(client))
        self.assertEqual("0\n", self.ok("ocre wait server"))
        # The server knows who it was
        match = re.fullmatch(r"ready\nstate connected\nlocal ([\d.]+):(\d+)\nremote ([\d.]+):(\d+)\n",
                             self.ok("ocre logs server"))
        self.assertTrue(match)
        self.assertEqual(str(self.port), match[2])
        if target.knows_clients:
            self.assertEqual(client.getsockname(), (match[3], int(match[4])))

    def test_same_device(self):
        # Not the port that QEMU forwards. Through the computer, this would also work without a loopback in the device.
        port = targets.Target.choose_port(target)
        self.device = f"-D /s=tcp_server,port={port}"
        self.start("server", "open /s out ready serve /s 1")
        self.assertEqual("hello\n", self.ok(
            f"ocre run --rm -D /c=tcp_client,dst=127.0.0.1,port={port} cli connect /c put /c hello next /c 1"))
        self.assertEqual("0\n", self.ok("ocre wait server"))

    def test_same_port(self):
        self.start("one", "open /s out ready accept /s x put x 1 wait")
        two = f"{self.device} cli open /s"
        self.assertEqual(("", "104\n"), self.run_and_wait(two))
        client = self.connect()
        self.assertEqual(b"1\n", receive_bytes(client, 2))
        self.assertEqual(("", "104\n"), self.run_and_wait(two))
        # When the first one ends, the port is free at once, also with a connection that was open
        self.ok("ocre kill one")
        self.assertEqual("137\n", self.ok("ocre wait one"))
        self.assertEqual(("", "0\n"), self.run_and_wait(two))
        self.assertEqual("", self.receive(client))

    def test_start_again(self):
        self.start("c", "open /s out ready accept /s x put x 1")
        for _ in range(3):
            # The server ends the connection first, so the system still knows it
            self.assertEqual("1\n", self.receive(self.connect()))
            self.assertEqual("0\n", self.ok("ocre wait c"))
            self.ok("ocre start c")
            self.wait_for_log("c", "ready\n")

    def test_end(self):
        # While it waits for a client, and for data
        for command, status in (("kill", "137\n"), ("stop", "143\n")):
            for connected in (False, True):
                with self.subTest(command, connected=connected):
                    self.start("c", "open /s out ready accept /s x next x 1")
                    client = self.connect() if connected else None
                    first.wait(0.3)
                    start = time.monotonic()
                    self.ok(f"ocre {command} c")
                    self.assertEqual(status, self.ok("ocre wait c"))
                    self.assertLess(time.monotonic() - start, 5)
                    if client:
                        self.assertEqual("", self.receive(client))
                    self.ok("ocre rm c")

    def test_pause(self):
        self.start("c", "open /s out ready serve /s 1")
        self.ok("ocre pause c")
        # The system accepts the connection, and keeps what arrives
        client = self.connect()
        client.sendall(b"hello\n")
        client.settimeout(1)
        with self.assertRaises(socket.timeout):
            received = client.recv(100)
            status = self.ok("ocre ps c")
            self.fail(f"It has sent {received} while paused: {status}")
        self.ok("ocre unpause c")
        client.settimeout(10)
        self.assertEqual("hello\n", self.receive(client))
        self.assertEqual("0\n", self.ok("ocre wait c"))

    def test_lost_client(self):
        # With "out ready", there are too many words for the shell of Zephyr
        self.ok(f"ocre run -d -n c {self.device} cli "
                "open /s accept /s x finish x accept /s y finish y")
        first.wait(1)
        client = self.connect()
        client.sendall(b"lost\n")
        self.wait_for_log("c", "lost\n")
        # It ends without closing the connection
        client.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER,
                          struct.pack("ii", 1, 0))
        client.close()
        client = self.connect()
        client.sendall(b"next\n")
        client.close()
        self.assertEqual("0\n", self.ok("ocre wait c"))
        self.assertTrue(self.ok("ocre logs c").endswith("next\nend\n"))

    def test_client_chooses(self):
        # The container chooses the server
        address = f"{target.server}:{server.port}"
        self.assertEqual("This is not WebAssembly\nend\n", self.ok(
            f"ocre run --rm -D /n=net,connect cli talk /n/tcp/{address} 'GET /text.txt' out '' out end"))
        for path in ("", "/", f"/{target.server}", f"/{target.server}:", f"/x/../{address}/a", f"/{target.server}:1"):
            with self.subTest(path):
                self.assertEqual(("", "104\n"), self.run_and_wait(
                    f"-D /n=net,connect cli connect /n/tcp{path}"))

    @needs("interface")
    def test_interface(self):
        interface = f"interface={target.interface}"
        address = f"{target.server}:{server.port}"
        web = f"tcp_client,dst={target.server},port={server.port},"
        for device, path in ((f"/web={web}", "/web"), ("/net=net,", f"/net/tcp/{address}")):
            with self.subTest(device):
                self.assertEqual("This is not WebAssembly\nend\n", self.ok(
                    f"ocre run --rm -D {device}{interface} cli talk {path} 'GET /text.txt' out '' out end"))
                self.assertEqual(("", "104\n"), self.run_and_wait(
                    f"-D {device}interface=missing cli connect {path}"))
        self.device += f",{interface}"
        self.start("c", "open /s out ready serve /s 1")
        client = self.connect()
        client.sendall(b"hello\n")
        self.assertEqual("hello\n", self.receive(client))

    @needs("other_interface")
    def test_server_of_another_interface(self):
        # Who comes over the interface of the test is refused. QEMU itself accepts the connection, and then ends it.
        self.device += f",interface={target.other_interface}"
        self.start("c", "open /s out ready accept /s x put x hello")
        try:
            answer = self.receive(self.connect())
        except ConnectionError:
            answer = ""
        self.assertEqual("", answer)
        self.assertStatus("RUNNING", "c")
        if target.other_interface == "lo":
            # The programs of the same device can connect
            self.assertEqual("hello\n", self.ok(
                f"ocre run --rm -D /c=tcp_client,dst=127.0.0.1,port={self.port} cli connect /c next /c 1"))

    @needs("other_interface")
    def test_client_of_another_interface(self):
        # It cannot reach the server of the test
        command = "cli out ready connect /c out connected"
        address = f"dst={target.server},port={server.port}"
        device = f"-D /c=tcp_client,{address},interface="
        self.ok(f"ocre run -d -n c {device}{target.other_interface} {command}")
        self.wait_until_ready()
        # This one starts later. So when it has a connection, the first one would have it too.
        self.assertEqual("ready\nconnected\n", self.ok(
            f"ocre run --rm {device}{target.interface} {command}"))
        self.assertEqual("ready\n", self.ok("ocre logs c"))

    @needs("has_no_interfaces")
    def test_no_interface(self):
        for options in ("tcp_client,dst=x,port=80", "tcp_server,port=80", "net"):
            with self.subTest(options):
                self.refuses(f"ocre create -D /x={options},interface=eth0 cli",
                             "Failed to create container: The option 'interface' does not work on this system")


@needs("has_network")
class Udp(TestCase):
    """Containers with the driver net, and UDP"""

    def setUp(self):
        super().setUp()
        self.port = target.choose_port()

    def start(self, commands, device="/net=net,udp"):
        """A server for everybody. Returns a socket to talk to it."""
        path = f"/net/udp-listen/{self.port}"
        self.ok(f"ocre run -d -n server -D {device} cli "
                + commands.format(path))
        self.wait_until_ready("server")
        client = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.addCleanup(client.close)
        client.connect((target.address, self.port))
        return client

    def test_client(self):
        with serve(UdpAnswer, socketserver.ThreadingUDPServer) as port:
            path = f"/net/udp/{target.server}:{port}"
            commands = "cli connect {0} put {0} hello next {0} 1".format(
                path)
            for options in ("-k networking", "-D /net=net,udp"):
                with self.subTest(options):
                    self.assertEqual("The server got: hello\n", self.ok(
                        f"ocre run --rm {options} {commands}"))
            for options in ("connect", "listen"):
                with self.subTest(options):
                    self.assertEqual(("", "104\n"), self.run_and_wait(
                        f"-D /net=net,{options} {commands}"))
            if target.interface:
                self.assertEqual("The server got: hello\n", self.ok(
                    f"ocre run --rm -D /net=net,interface={target.interface} {commands}"))
                self.assertEqual(("", "104\n"), self.run_and_wait(
                    f"-D /net=net,interface=missing {commands}"))

    def test_server(self):
        client = self.start("connect {0} out ready next {0} 2")
        client.send(b"one\n")
        # When the first one is there, the second one cannot be before it
        for _ in range(100):
            if self.ok("ocre logs server").endswith("one\n"):
                break
            first.wait(0.1)
        client.send(b"two\n")
        self.assertEqual("0\n", self.ok("ocre wait server"))
        match = re.fullmatch(r"ready\n([\d.]+):(\d+)\none\n\1:\2\ntwo\n",
                             self.ok("ocre logs server"))
        self.assertTrue(match)
        if target.knows_clients:
            self.assertEqual(client.getsockname(), (match[1], int(match[2])))

    def test_same_port(self):
        self.start("connect {0} out ready wait")
        self.assertEqual(("", "104\n"), self.run_and_wait(
            f"-k networking cli connect /net/udp-listen/{self.port}"))
        # The first one still has it
        self.assertStatus("RUNNING", "server")

    def test_start_again(self):
        self.start("connect {0} out ready wait")
        # TCP and UDP have different ports with the same number
        self.ok(
            f"ocre run --rm -k networking cli connect /net/tcp-listen/{self.port}")
        for command, status in (("stop", "143\n"), ("start", None), ("kill", "137\n")):
            self.ok(f"ocre {command} server")
            if status:
                self.assertEqual(status, self.ok("ocre wait server"))
            else:
                self.wait_until_ready("server")
        self.ok(
            f"ocre run --rm -k networking cli connect /net/udp-listen/{self.port}")

    def test_nobody_reads(self):
        # What arrives is lost, but it does not stop the rest of the device
        client = self.start("connect {0} out ready wait")
        for _ in range(100):
            client.send(b"x" * 1000)
            if target.system == "zephyr-qemu":
                # If too many come at once, the driver discards some. The network card of QEMU does not free their
                # space, and then never receives anything again. A real one does.
                time.sleep(0.02)
        path = f"/net/tcp/{target.server}:{server.port}"
        self.assertEqual("This is not WebAssembly\nend\n", self.ok(
            f"ocre run --rm -k networking cli talk {path} 'GET /text.txt' out '' out end"))
        self.assertStatus("RUNNING", "server")


class PublicServer(TestCase):
    """The firmware of a release, with a server in the internet. The other tests have their own servers and authorities."""

    @needs("has_public_server")
    def test_public_server(self):
        # GitHub sends the client to another server, which has a large certificate. So it needs the most memory, also
        # while other containers run and somebody uses SSH. The file is not an image, and only its content can tell this.
        # In the simulators, the way to the internet is the proxy of the tests. This can restart the daemon.
        if not target.has_several_public_servers:
            self.use_proxy()
            ImageServer.ports.add(443)
            self.addCleanup(ImageServer.ports.discard, 443)
        self.ok("ocre run -d -n c cli wait")
        output, success = first.run(
            "ocre load https://github.com/project-ocre/ocre-runtime/raw/main/LICENSE", 120)
        self.assertFalse(success, output)
        self.assertIn(
            "Failed to load image: The file is not valid: it is not a tar file", output)

    @needs("has_several_public_servers")
    def test_several_public_servers(self):
        # With low and high addresses, and with authorities of several companies
        for url in ("https://dns.google/resolve?name=example.com", "https://gitlab.com/robots.txt",
                    "https://raw.githubusercontent.com/project-ocre/ocre-runtime/main/LICENSE"):
            with self.subTest(url):
                output, success = first.run(f"ocre load '{url}'", 120)
                self.assertFalse(success, output)
                # A short one is not even as long as a tar file
                self.assertIn(
                    "Failed to load image: The file is not valid: ", output)

    @needs("has_several_public_servers")
    def test_public_registry(self):
        name = "ghcr.io/project-ocre/samples/hello-world:edge"
        self.pulled.append(name)
        output, success = first.run(f"ocre pull {name}", 180)
        self.assertTrue(success, output)
        self.assertIn(name, self.images())
        self.assertIn("owered by", self.ok(f"ocre run --rm {name}"))


class RandomNumbers(TestCase):
    """A device without a source of random numbers"""

    def start_again(self):
        global first, second
        first, second = target.crash(first, second)

    @needs("has_random_device")
    def test_missing_device(self):
        # It tells what is missing, and nothing uses numbers that others can predict
        self.addCleanup(self.start_again)
        terminal, start = target.start_without_random(second)
        self.addCleanup(terminal.close)
        self.assertIn("There are no random numbers, so https, SSH and containers without a name do not work. Start QEMU "
                      "with this option: -device virtio-rng-device,bus=virtio-mmio-bus.1\n", start)
        output, success = terminal.run(
            f"ocre load https://{target.server}:{server.port}/cli.tar")
        self.assertFalse(success, output)
        self.assertIn(
            "Failed to load image: Failed to prepare https: ", output)
        # What does not need them still works
        output, success = terminal.run(f"ocre load {server.url('cli.tar')}")
        self.assertTrue(success, output)
        output, success = terminal.run("ocre create cli")
        self.assertFalse(success, output)
        output, success = terminal.run(
            "ocre create -n c -D /dev/random=random cli")
        self.assertFalse(success, output)
        self.assertEqual(("hello\n", True), terminal.run(
            "ocre run --rm -n c cli out hello"))


class SharedMemory(TestCase):
    """Containers with the ocre:shared_heap capability"""

    @needs("has_no_shared_memory")
    def test_not_in_the_firmware(self):
        for command in ("create", "run -d", "run"):
            self.refuses(f"ocre {command} -n c -k ocre:shared_heap cli",
                         "Failed to create container: The capability 'ocre:shared_heap' is not in this build: "
                         "CONFIG_OCRE_SHARED_HEAP")
        self.assertEqual({}, self.containers())

    @needs("has_shared_memory")
    @needs("has_network")
    def test_shared(self):
        # Each one adds one to the same byte, and exits with the value from before
        self.pull("shared_heap")
        for name in ("a", "b"):
            self.ok(
                f"ocre create -n {name} -k ocre:shared_heap shared_heap")
        values = []
        for name in ("a", "b", "a"):
            first.run(f"ocre start {name}")
            values.append(int(self.ok(f"ocre wait {name}")))
        # On Linux, the memory stays there after the test
        self.assertEqual(
            [(values[0] + i) % 256 for i in range(3)], values)
        # Without the capability, there is no memory at this address
        self.assertEqual("134\n", self.run_and_wait("shared_heap")[1])


class Devices(TestCase):
    """Virtual files, which are served by drivers"""

    def test_timer(self):
        start = time.monotonic()
        # Each time that it is opened, it is another timer
        self.assertEqual("1\n1\n", self.ok("ocre run --rm -D /dev/tick=timer,once=300 cli "
                                           "read /dev/tick read /dev/tick"))
        self.assertGreater(time.monotonic() - start, 0.6)
        # Only the first time is short
        self.ok(
            "ocre run -d -n c -D /dev/tick=timer,every=3600s,after=300 cli read /dev/tick")
        self.wait_for_log("c", "1\n")
        self.ok("ocre kill c")

    def test_timerfd(self):
        # The example of docs/using/vfs/drivers/timerfd.md starts one. This one does not run, so it is not at its end.
        self.ok(
            "ocre run -d -n c -D /dev/timerfd=timerfd cli out ready read /dev/timerfd")
        self.wait_for_log("c", "ready\n")
        first.wait(0.5)
        self.assertStatus("RUNNING", "c")
        self.ok("ocre stop c")
        self.assertEqual("143\n", self.ok("ocre wait c"))

    def test_null(self):
        options = "-D /dev/null=null -D /empty=null"
        self.assertEqual("end\n", self.ok(f"ocre run --rm {options} cli "
                                          "write /dev/null hello read /dev/null read /empty out end"))
        # Only the containers that have it
        self.assertEqual(("", "104\n"), self.run_and_wait(
            "cli read /dev/null"))

    def test_several_containers(self):
        # Zephyr has a limited number of mutexes, and each of these containers needs some of them, also if it does not run
        for number in range(8):
            self.ok(f"ocre create -n c{number} -D /dev/null=null cli "
                    f"write /dev/null hello out {number}")
        for number in range(8):
            self.ok(f"ocre start c{number}")
            self.assertEqual("0\n", self.ok(f"ocre wait c{number}"))
            self.assertEqual(f"{number}\n", self.ok(f"ocre logs c{number}"))

    def test_random(self):
        for options in ("random,nowait", "random"):
            with self.subTest(options):
                # What is written is discarded. A read never returns more than this, on all the systems.
                command = f"-D /dev/random={options} cli write /dev/random seed " \
                    "open /dev/random size /dev/random size /dev/random"
                if options == "random" and not target.has_secure_random:
                    self.refuses(f"ocre create {command}",
                                 "Failed to create container: This system has no random numbers that are good enough "
                                 "for keys. With the option nowait, the container gets numbers that can be predicted")
                    continue
                self.assertEqual("0256\n0256\n",
                                 self.ok(f"ocre run --rm {command}"))
        self.refuses("ocre create -D /dev/random=random,nowait=1 cli",
                     "Failed to create container: The only option is nowait, which has no value")

    def test_errors(self):
        # The messages are the ones of docs/using/vfs/Mounting.md
        one = target.make_directory(first, "one")
        for device, message in (
                ("/a", "must be PATH=DRIVER[,OPTION[=VALUE]]..."),
                ("/a=", "must be PATH=DRIVER[,OPTION[=VALUE]]..."),
                ("/a=,ro", "must be PATH=DRIVER[,OPTION[=VALUE]]..."),
                ("a=null", "path must be absolute")):
            with self.subTest(device):
                self.fails(f"ocre create -D {device} cli",
                           f"Invalid device format: '{device}': {message}")
        for options, message in (
                ("-D /a=missing", "There is no driver 'missing'"),
                ("-D /a=null,x",
                 "The driver 'null' does not have the option 'x'"),
                ("-D /a=timer,once=1,once=1",
                 "The option 'once' was given twice"),
                ("-D /a=tcp_client,dst=x,port=0",
                 "Invalid value for the option 'port': '0'"),
                ("-D /a=null -D /a=null", "Something else is mounted on '/a'"),
                (f"-v {one}:/a -v {one}:/b/../a/",
                 "Something else is mounted on '/a'"),
                (f"-v {one}/missing:/a",
                 f"Cannot use '{one}/missing': No such file or directory"),
                ("-D /a/../..=null",
                 "The path of '/a/../..=null' is outside of the root directory"),
                (f"-v {one}:/a -D /a=null",
                 "Something else is mounted on '/a'"),
                (f"-k filesystem -D /=bind,src={one}",
                 "Something else is mounted on '/'"),
                ("-D /=null", "Only a directory can be mounted on '/'"),
                (f"-D /a:b=bind,src={one}",
                 "The path of a directory cannot have ':': '/a:b'"),
                ("-D /a=timer,once=0", TIMER_OPTIONS)):
            with self.subTest(options):
                self.refuses(f"ocre create {options} cli",
                             f"Failed to create container: {message}")

    def test_saved(self):
        # The devices are still there each time that it is started
        self.ok("ocre create -n c -D /dev/null=null -k filesystem cli "
                "write /dev/null nothing read /dev/null write /a.txt hello read /a.txt")
        for _ in range(3):
            self.assertEqual("hello\n", self.ok("ocre start c"))

    def test_kill(self):
        # It waits for one hour
        self.ok(
            "ocre run -d -n c -D /dev/tick=timer,once=3600000 cli out ready read /dev/tick")
        for _ in range(2):
            self.wait_for_log("c", "ready\n")
            self.assertStatus("RUNNING", "c")
            self.ok("ocre kill c")
            self.assertEqual("137\n", self.ok("ocre wait c"))
            self.ok("ocre start c")
        self.ok("ocre kill c")

    def test_stop(self):
        # While it waits for one hour. The handler runs immediately, and not only when the container is killed.
        self.ok("ocre run -d -n c -D /dev/tick=timer,once=3600000 cli "
                "on-stop continue out ready read /dev/tick exit 3")
        self.wait_for_log("c", "ready\n")
        start = time.monotonic()
        self.ok("ocre stop c")
        self.assertLess(time.monotonic() - start, 5)
        self.assertEqual("3\n", self.ok("ocre wait c"))
        self.assertEqual("ready\nstopping\n", self.ok("ocre logs c"))
        self.ok("ocre rm c")
        # Without a handler
        self.ok(
            "ocre run -d -n c -D /dev/tick=timer,once=3600000 cli out ready read /dev/tick")
        self.wait_for_log("c", "ready\n")
        self.ok("ocre stop c")
        self.assertEqual("143\n", self.ok("ocre wait c"))

    def test_pause(self):
        # It writes how many times the timer has expired since the last time. This is 1 if it is fast enough.
        self.ok(
            "ocre run -d -n c -D /dev/tick=timer,every=100 cli read /dev/tick")
        first.wait(0.5)
        for _ in range(2):
            self.ok("ocre pause c")
            self.assertStatus("PAUSED", "c")
            first.wait(0.3)
            before = self.ok("ocre logs c")
            first.wait(1)
            self.assertEqual(before, self.ok("ocre logs c"))
            self.ok("ocre unpause c")
            first.wait(0.5)
            after = self.ok("ocre logs c")
            self.assertTrue(after.startswith(before), after)
            # The file is still open, and nothing was lost. The read that waited can have got one of them already.
            counts = [int(line) for line in after[len(before):].splitlines()]
            self.assertGreaterEqual(max(counts[:2]), 8, counts)
            self.assertGreater(len(counts), 2)

    def test_kill_while_paused(self):
        self.ok(
            "ocre run -d -n c -D /dev/tick=timer,every=100 cli read /dev/tick")
        for _ in range(2):
            first.wait(0.5)
            self.ok("ocre pause c")
            first.wait(0.3)
            before = self.ok("ocre logs c")
            self.assertNotEqual("", before)
            self.ok("ocre kill c")
            self.assertEqual("137\n", self.ok("ocre wait c"))
            self.assertEqual(before, self.ok("ocre logs c"))
            # The next time, it is not paused anymore
            self.ok("ocre start c")
            self.assertStatus("RUNNING", "c")
        self.ok("ocre kill c")

    def test_bind_file(self):
        one = target.make_directory(first, "one")
        self.ok(f"ocre run --rm -v {one}:/one cli write /one/a.txt hello")
        file = f"bind,src={one}/a.txt"
        self.assertEqual("hello\n", self.ok(
            f"ocre run --rm -D /etc/app.conf={file},ro cli read /etc/app.conf"))
        self.assertEqual(("", "104\n"), self.run_and_wait(
            f"-D /etc/app.conf={file},ro cli write /etc/app.conf changed"))
        self.assertEqual("Warning: The container can change '/b', because it is also mounted at '/a', which is not "
                         "read-only\nchanged\n", self.ok(
                             f"ocre run --rm -D /a={file} -D /b={file},ro cli write /a changed read /b"))
        for options in ("", "ro,"):
            self.refuses(f"ocre create -D /a=bind,{options}src={one}/missing.txt cli",
                         f"Failed to create container: Cannot use '{one}/missing.txt': No such file or directory")

    def test_bind_directory(self):
        one = target.make_directory(first, "one")
        options = (f"-D /rw=bind,src={one} -D /ro=bind,ro,src={one} "
                   "-D /ro/null=null")
        warning = "Warning: The container can change '/ro', because it is also mounted at '/rw', which is not read-only\n"
        self.assertEqual(f"{warning}hello\n", self.ok(
            f"ocre run --rm {options} cli write /rw/a.txt hello write /ro/null nothing read /ro/a.txt"))
        self.assertEqual((warning, "104\n"), self.run_and_wait(
            f"{options} cli write /ro/a.txt changed"))
        self.assertEqual((warning, "104\n"), self.run_and_wait(
            f"{options} cli write /ro/b.txt new"))
        self.assertEqual((warning, "104\n"), self.run_and_wait(
            f"{options} cli read /ro/../../a.txt"))
        self.assertEqual(f"{warning}hello\n", self.ok(
            f"ocre run --rm {options} cli read /rw/a.txt"))

    @needs("has_network")
    def test_tcp_client(self):
        # The container does not have the network, only this server
        web = f"/net/web=tcp_client,dst={target.server},port={server.port}"
        output = self.ok(
            f"ocre run --rm -D {web} cli talk /net/web 'GET /text.txt' out '' out end")
        self.assertEqual("This is not WebAssembly\nend\n", output)
        refused = f"/net/refused=tcp_client,dst={target.server},port=1"
        self.assertEqual(("", "104\n"), self.run_and_wait(
            f"-D {refused} cli read /net/refused"))

    @needs("gpio_port")
    def test_gpio(self):
        led = f"/dev/led=gpio,port={target.gpio_port},pin={target.gpio_pin}"
        self.assertEqual("1\n0\n", self.ok(f"ocre run --rm -D {led},out cli write /dev/led/value 1 read /dev/led/value "
                                           "write /dev/led/value toggle read /dev/led/value"))
        self.refuses(f"ocre create -D {led},edge=sharp cli",
                     "Failed to create container: Invalid value for the option 'edge': 'sharp'")
        self.refuses(f"ocre create -D {led},out,edge=both cli",
                     "Failed to create container: A pin can have out, which has no value, or edge=rising|falling|both, "
                     "but not both of them")

    @needs("led")
    def test_gpio_name(self):
        led = f"/dev/led=gpio,name={target.led}"
        # At the end, it is off
        self.assertEqual("1\n0\n", self.ok(f"ocre run --rm -D {led},out cli write /dev/led/value toggle read /dev/led/value "
                                           "write /dev/led/value toggle read /dev/led/value"))
        self.refuses("ocre create -D /dev/led=gpio,name=missing,out cli",
                     "Failed to create container: This board does not have a pin with the name 'missing'")

    @needs("has_gpio_inputs")
    def test_gpio_input(self):
        port, pin = target.gpio_port, target.gpio_pin
        button = f"/dev/button=gpio,port={port},pin={pin}"
        # Nobody presses it
        for options, level in target.pulled_levels.items():
            self.assertEqual(f"{level}\n", self.ok(
                f"ocre run --rm -D {button},{options} cli read /dev/button/value"), options)
        for options in ("low,pull=up,edge=rising", "edge=falling", "edge=both"):
            self.ok(f"ocre create -n c -D {button},{options} cli")
            self.ok("ocre rm c")

    @needs("pins")
    def test_gpio_one_owner(self):
        # Until the container is removed, nobody else can have the pin, also with the same options
        for pin, uses in target.pins.items():
            for options in uses:
                self.ok(
                    f"ocre create -n a -D /dev/x=gpio,{pin}{options} cli")
                for others in uses:
                    self.fails(f"ocre create -D /dev/x=gpio,{pin}{others} cli",
                               "Failed to create container: A container already has")
                self.ok("ocre rm a")

    @needs("led")
    def test_gpio_until_removed(self):
        led = f"gpio,name={target.led},out"
        # Not twice in the same container. When this fails, the pin is free again.
        self.fails(f"ocre create -D /dev/x={led} -D /dev/y={led} cli",
                   "Failed to create container: A container already has")
        self.ok(f"ocre run -d -n a -D /dev/x={led} cli wait")
        self.fails(f"ocre create -D /dev/x={led} cli",
                   "Failed to create container: A container already has")
        self.ok("ocre stop a")
        self.fails(f"ocre create -D /dev/x={led} cli",
                   "Failed to create container: A container already has")
        self.ok("ocre rm a")
        self.ok(f"ocre create -n b -D /dev/x={led} cli")

    @needs("gpio_port")
    @needs("gpio_name")
    def test_gpio_name_and_port(self):
        # Both are the same pin
        port, pin = target.gpio_port, target.gpio_pin
        pins = (f"port={port},pin={pin}", f"name={target.gpio_name}")
        for one, other in (pins, reversed(pins)):
            self.ok(f"ocre create -n a -D /dev/x=gpio,{one},out cli")
            self.fails(f"ocre create -D /dev/x=gpio,{other},out cli",
                       "Failed to create container: A container already has")
            self.ok("ocre rm a")

    @needs("has_connected_button")
    def test_gpio_button(self):
        led = "ocre run --rm -D /dev/led=gpio,name=led0,out cli write /dev/led/value"
        button = "/dev/button=gpio,name=sw0"
        self.assertEqual(
            "0\n", self.ok(f"ocre run --rm -D {button} cli read /dev/button/value"))
        for edge, pressed, released in (("rising", "1\n", "1\n"), ("falling", "", "0\n"), ("both", "1\n", "1\n0\n")):
            # One container waits for what another one does, with another pin
            self.ok(f"ocre run -d -n a -D {button},edge={edge} cli open /dev/button/edge out ready "
                    f"next /dev/button/edge {released.count(chr(10))}")
            self.wait_for_log("a", "ready\n")
            self.ok(f"{led} 1")
            self.wait_for_log("a", f"ready\n{pressed}")
            self.ok(f"{led} 0")
            self.assertEqual("0\n", self.ok("ocre wait a"))
            self.assertEqual(f"ready\n{released}", self.ok("ocre logs a"))
            self.ok("ocre rm a")
        # Reading the level does not take the change away
        go = "/dev/go=messages,topic=go"
        self.ok(f"ocre run -d -n a -D {go} -D {button},edge=both cli ls /dev/button "
                "open /dev/button/edge await /dev/go read /dev/button/value next /dev/button/edge 1")
        self.wait_for_log("a", "value\nedge\nready\n")
        self.ok(f"{led} 1")
        self.ok(f"ocre run --rm -D {go} cli write /dev/go go")
        self.assertEqual("0\n", self.ok("ocre wait a"))
        self.assertEqual("value\nedge\nready\n1\n1\n",
                         self.ok("ocre logs a"))
        self.ok(f"{led} 0")
        self.ok("ocre rm a")
        # A container that is refused does not take the changes away from the one that waits
        self.ok(f"ocre run -d -n a -D {button},edge=rising cli "
                "open /dev/button/edge out ready next /dev/button/edge 1")
        self.wait_for_log("a", "ready\n")
        for options in ("", ",edge=rising", ",edge=falling", ",out"):
            self.fails(f"ocre create -D {button}{options} cli",
                       "Failed to create container: A container already has")
        self.ok(f"{led} 1")
        self.assertEqual("0\n", self.ok("ocre wait a"))
        self.assertEqual("ready\n1\n", self.ok("ocre logs a"))
        self.ok(f"{led} 0")
        # An output cannot be an input, the console is not a pin, there is only one port, and it does not have this pin
        for options in ("name=led0", "name=led0,edge=both", "name=console", "name=", "name=../dev/led0",
                        "port=gpio1,pin=0", "port=gpio0,pin=1000000000"):
            self.fails(f"ocre create -D /dev/x=gpio,{options} cli",
                       "Failed to create container: ")

    @needs("can_change_pins")
    def test_gpio_changes(self):
        button = f"/dev/button=gpio,name={target.button}"
        for edge, up, down in (("rising", "1\n", ""), ("falling", "", "0\n"), ("both", "1\n", "0\n")):
            target.change_pin(0)
            self.ok(f"ocre run -d -n a -D {button},edge={edge} cli open /dev/button/edge out ready "
                    f"next /dev/button/edge {len(up + down) // 2}")
            self.wait_for_log("a", "ready\n")
            target.change_pin(1)
            self.wait_for_log("a", f"ready\n{up}")
            target.change_pin(0)
            self.assertEqual("0\n", self.ok("ocre wait a"))
            self.assertEqual(f"ready\n{up}{down}", self.ok("ocre logs a"))
            self.ok("ocre rm a")
        # The level alone, also inverted
        pin = f"/dev/button=gpio,port={target.gpio_port},pin=1"
        for level in (1, 0):
            target.change_pin(level)
            for options, expected in (("", level), (",low", 1 - level)):
                self.assertEqual(f"{expected}\n", self.ok(
                    f"ocre run --rm -D {pin}{options} cli read /dev/button/value"))

    @needs("has_mmio")
    def test_mmio(self):
        registers = target.registers
        self.ok(
            f"ocre run -d -n a -D /dev/x=mmio,addr={registers:#x},size=0x20,width=4,ro cli wait")
        # Each register belongs to one container until it is removed
        others = (f"addr={registers:#x},size=0x20,ro",
                  f"addr={registers + 0x1c:#x},size=8", f"addr={registers + 4:#x},size=4,ro")
        for options in others:
            self.fails(f"ocre create -D /dev/x=mmio,{options} cli",
                       "Failed to create container: A container already has the registers")
        self.ok(
            f"ocre create -n b -D /dev/x=mmio,addr={registers + 0x20:#x},size=4 cli")
        self.ok("ocre rm b")
        self.ok("ocre stop a")
        self.refuses(f"ocre create -D /dev/x=mmio,{others[0]} cli",
                     "Failed to create container: A container already has the registers from "
                     f"{registers:#x} to {registers + 0x1f:#x}")
        self.ok("ocre rm a")
        self.ok(f"ocre create -n b -D /dev/x=mmio,{others[0]} cli")
        self.ok("ocre rm b")
        if target.mmio_range:
            # Only who creates the firmware can change it. A container that does not run never uses the registers.
            start, end = target.mmio_range
            self.ok(
                f"ocre create -n c -D /dev/x=mmio,addr={end - 3:#x},size=4 cli")
            self.ok("ocre rm c")
            outside = "Invalid value for the option 'addr'"
            wrong = [(f"addr={end - 3:#x},size=8", "inside of what is allowed"),
                     (f"addr={end + 1:#x},size=4", outside),
                     (f"addr={2**32 + registers:#x},size=4", outside)]
            if start:
                wrong.append((f"addr={start - 4:#x},size=4", outside))
            for options, message in wrong:
                self.fails(
                    f"ocre create -D /dev/x=mmio,{options} cli", message)

    @needs("has_mmio_without_addresses")
    def test_mmio_without_addresses(self):
        # The driver is there, and not "There is no driver 'mmio'"
        self.refuses("ocre create -D /dev/x=mmio,addr=0x40000000,size=4 cli",
                     "Failed to create container: This firmware does not allow any address. Set "
                     "CONFIG_OCRE_VFS_MMIO_START and CONFIG_OCRE_VFS_MMIO_END in its configuration")


@needs("has_wasi_sdk")
@needs("examples")
class Documentation(TestCase):
    """The examples of the virtual files, as they are in the documentation"""

    def setUp(self):
        super().setUp()
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.port = target.choose_port()
        self.examples = examples.Examples()
        self.examples.build(directory.name)
        self.files = {path.name: path.read_bytes()
                      for path in pathlib.Path(directory.name).iterdir()
                      if path.suffix in (".tar", ".wasm")}
        images.update(self.files)
        self.addCleanup(self.remove_files)

    def remove_files(self):
        for name in self.files:
            del images[name]

    def prepare(self, command):
        """What is different from the computer of a reader"""
        # This server is on the computer, and the other one is in a container
        for separator in (":", ",port="):
            command = command.replace(f"127.0.0.1{separator}8000",
                                      f"{target.server}{separator}{server.port}")
        command = command.replace("8080", str(self.port))
        command = command.replace("port=gpiochip0,pin=17", "port=gpio0,pin=0")
        if target.gpio_port:
            command = command.replace(
                "port=gpio0,pin=0", f"port={target.gpio_port},pin={target.gpio_pin}")
        elif target.led:
            command = command.replace(
                "port=gpio0,pin=0", f"name={target.led}")
        if "linux" in target.examples:
            command = command.replace("/tmp/", f"{target.directory}/")
        return command

    def run_example(self, example, change=lambda command: command):
        names = {word for command in example.commands for word in command.split()
                 if word.replace(":1.0", ".tar") in self.files}
        for name in names:
            file = server.url(name.replace(":1.0", ".tar"))
            output = self.ok(f"ocre load {file}", timeout=60)
            # On Linux, the progress is before it
            self.assertTrue(output.endswith(f"Loaded {name}\n"), output)
        # The exit code of the last one can be the one of a program that shows an error
        for command in example.commands[:-1]:
            self.ok(self.prepare(change(command)))
            if "ocre run -d " in command:
                # A program for the network needs a moment until it listens
                first.wait(1)
        output, _ = first.run(self.prepare(change(example.commands[-1])))
        self.assertEqual(example.output, output)
        # The ones that ran in the background
        for name in self.containers():
            # The last one has its answer, but it can still be about to end
            self.ok(f"ocre wait {name}")
            self.ok(f"ocre rm {name}")
        for name in names:
            self.ok(f"ocre image rm {name}")

    @needs("has_network")
    def test_examples(self):
        if isinstance(target, targets.Zephyr):
            # This would write at the end of the file
            first.run("fs rm /lfs/app.conf")
        count = 0
        for example in self.examples.runs:
            if set(target.examples) & set(example.targets):
                count += 1
                with self.subTest(example.commands[-1], page=example.page):
                    self.run_example(example)
        self.assertGreater(count, 0)

    @needs("has_linux_devices")
    def test_serial_port(self):
        master, slave = os.openpty()
        example, = (
            run for run in self.examples.runs if "serial" in run.targets)

        def answer():
            received = b""
            while not received.endswith(b"version\n"):
                received += os.read(master, 100)
            # In two parts
            os.write(master, b"1.")
            time.sleep(0.1)
            os.write(master, b"2\n")

        device = threading.Thread(target=answer, daemon=True)
        device.start()
        self.run_example(example, lambda command: command.replace(
            "/dev/ttyUSB0", os.ttyname(slave)))
        device.join(5)
        self.assertFalse(device.is_alive())
        os.close(master)
        os.close(slave)


class Messages(TestCase):
    """The driver of the virtual files that connects containers"""

    def start(self, name, arguments):
        """Start a container in the background. It has to write "ready" when it has its files open."""
        self.ok(f"ocre run -d -n {name} {arguments}")
        self.wait_for_log(name, "ready\n")

    def send(self, device, *commands):
        """Run another container that sends something. It never waits for the ones that read."""
        self.assertEqual("", self.ok(
            f"ocre run --rm -D {device} cli {' '.join(commands)}"))

    def assertReceived(self, expected, name):
        """The container ends after it got everything"""
        self.assertEqual("0\n", self.ok(f"ocre wait {name}"))
        self.assertEqual("ready\n" + expected, self.ok(f"ocre logs {name}"))

    def topics(self, device="/bus=messages"):
        return self.ok(f"ocre run --rm -D {device} cli ls /bus").splitlines()

    def test_several_readers(self):
        # It does not matter how a container reaches the topic
        self.start("one", "-D /in=messages,topic=a cli "
                   "open /in out ready next /in 2")
        self.start("two", "-D /bus=messages cli "
                   "open /bus/a open /bus/b out ready next /bus/a 2 next /bus/b 1")
        self.send("/out=messages,topic=a,wo", "write /out 1", "write /out 2")
        self.send("/out=messages,topic=b", "write /out 3")
        self.assertReceived("1\n2\n", "one")
        self.assertReceived("1\n2\n3\n", "two")

    def test_late_reader(self):
        # Without any reader, and then with one that is not interested
        self.send("/bus=messages", "write /bus/a 1")
        self.start(
            "other", "-D /bus=messages cli open /bus/b out ready wait")
        self.send("/bus=messages", "write /bus/a 2")
        self.start(
            "c", "-D /bus=messages cli open /bus/a out ready next /bus/a 1")
        self.send("/bus=messages", "write /bus/a 3")
        self.assertReceived("3\n", "c")

    def test_slow_reader(self):
        # It does not read until the other container already sent everything
        self.start("slow", "-D /bus=messages cli open /bus/a open /bus/go "
                   "out ready next /bus/go 1 next /bus/a 16")
        self.start("fast", "-D /in=messages,topic=a cli "
                   "open /in out ready next /in 1")
        self.send("/bus=messages", "send /bus/a 20")
        self.send("/bus=messages", "write /bus/go go")
        # Only the oldest ones are lost
        self.assertReceived(
            "go\n" + "".join(f"line {n:06}\n" for n in range(5, 21)), "slow")
        self.assertEqual("0\n", self.ok("ocre wait fast"))

    def test_lost(self):
        # It knows how many messages it lost
        self.start("slow", "-D /bus=messages,lost cli open /bus/a open /bus/go "
                   "out ready next /bus/go 1 next /bus/a 16")
        self.send("/bus=messages", "send /bus/a 20")
        self.send("/bus=messages", "write /bus/go go")
        self.assertReceived("0\ngo\n4\nline 000005\n" + "".join(
            f"0\nline {n:06}\n" for n in range(6, 21)), "slow")
        self.start("all", "-D /bus=messages,ro,lost cli "
                   "open /bus/.all out ready next /bus/.all 1")
        self.send("/bus=messages", "write /bus/a 1")
        self.assertReceived("a\n0\n1\n", "all")

    def test_lost_with_several_senders(self):
        # At the same time. Each message is either received or counted.
        self.start("reader", "-D /bus=messages,lost cli open /bus/a open /bus/go "
                   "out ready next /bus/go 1 next /bus/a 16")
        for name in ("one", "two", "three"):
            self.ok(
                f"ocre run -d -n {name} -D /bus=messages,wo cli send /bus/a 100")
        for name in ("one", "two", "three"):
            self.assertEqual("0\n", self.ok(f"ocre wait {name}"))
        self.send("/bus=messages", "write /bus/go go")
        self.assertEqual("0\n", self.ok("ocre wait reader"))
        lines = self.ok("ocre logs reader").splitlines()[3:]
        self.assertEqual(32, len(lines), lines)
        self.assertEqual(300, sum(map(int, lines[::2])) + 16)

    def test_reader_never_reads(self):
        self.start(
            "c", "-D /bus=messages cli open /bus/a open /bus/.all out ready wait")
        self.send("/bus=messages", "send /bus/a 500")
        self.assertStatus("RUNNING", "c")

    def check_killed_reader(self, kill):
        self.start("killed", "-D /bus=messages cli open /bus/a open /bus/b "
                   "out ready next /bus/a 1")
        self.start(
            "c", "-D /bus=messages cli open /bus/a out ready next /bus/a 1")
        self.assertEqual(["a", "b"], self.topics())
        kill()
        self.assertEqual("137\n", self.ok("ocre wait killed"))
        self.assertEqual("ready\n", self.ok("ocre logs killed"))
        self.assertEqual(["a"], self.topics())
        self.send("/bus=messages", "write /bus/a 1")
        self.assertReceived("1\n", "c")
        self.assertEqual([], self.topics())
        # It can continue later
        self.ok("ocre start killed")
        self.wait_for_log("killed", "ready\n")
        self.send("/bus=messages", "write /bus/a 2")
        self.assertReceived("2\n", "killed")

    def test_killed_reader(self):
        self.check_killed_reader(lambda: self.ok("ocre kill killed"))

    @needs("can_signal_processes")
    def test_crashed_reader(self):
        # Its process cannot do anything before it ends
        processes = {}

        def start(name, arguments, start=self.start):
            before = set(target.container_processes())
            start(name, arguments)
            processes[name] = set(target.container_processes()) - before

        self.start = start
        self.check_killed_reader(
            lambda: target.send_signal(signal.SIGKILL, processes["killed"]))

    def test_stop(self):
        self.start("c", "-D /bus=messages cli on-stop continue open /bus/a "
                   "out ready next /bus/a 1")
        start = time.monotonic()
        self.ok("ocre stop c")
        self.assertLess(time.monotonic() - start, 5)
        # The read was interrupted
        self.assertEqual("107\n", self.ok("ocre wait c"))

    def test_buses(self):
        self.start("one", "-D /in=messages,topic=a,bus=one cli "
                   "open /in out ready next /in 1")
        self.start("default", "-D /in=messages,topic=a cli "
                   "open /in out ready next /in 1")
        self.assertEqual(["a"], self.topics("/bus=messages,bus=one"))
        self.assertEqual([], self.topics("/bus=messages,bus=two"))
        self.send("/out=messages,topic=a,bus=two", "write /out 2")
        self.send("/bus=messages,bus=default", "write /bus/a 0")
        self.send("/bus=messages,bus=one", "write /bus/a 1")
        self.assertReceived("0\n", "default")
        self.assertReceived("1\n", "one")
        # The container cannot choose another one
        for path in ("/bus/../one/a", "/bus/one/a", "/bus/..", "/bus/one,a", "/bus/.a", "/bus/A"):
            with self.subTest(path):
                self.assertEqual(("", "104\n"), self.run_and_wait(
                    f"-D /bus=messages cli write {path} 1"))

    @needs("has_other_context")
    def test_other_context(self):
        self.start(
            "c", "-D /in=messages,topic=a cli open /in out ready next /in 1")
        with target.other_context() as other:
            self.assertEqual("", self.ok(
                f"{other} run --rm -D /bus=messages cli ls /bus write /bus/a 1"))
        self.send("/bus=messages", "write /bus/a 2")
        self.assertReceived("2\n", "c")

    def test_permissions(self):
        self.start("reader", "-D /ro=messages,ro cli open /ro/a open /ro/.all "
                   "out ready next /ro/a 1 next /ro/.all 1")
        for arguments, status in (
                ("-D /x=messages,ro cli write /x/a 1", 104),
                ("-D /x=messages,topic=a,ro cli write /x 1", 104),
                ("-D /x=messages,wo cli open /x/a", 104),
                ("-D /x=messages,topic=a,wo cli open /x", 104),
                # The names of the topics are also a secret
                ("-D /x=messages,wo cli ls /x", 105),
                ("-D /x=messages,wo cli open /x/.all", 104)):
            with self.subTest(arguments):
                self.assertEqual(("", f"{status}\n"),
                                 self.run_and_wait(arguments))
        self.send("/x=messages,wo", "write /x/a 1")
        self.assertReceived("1\na\n1\n", "reader")
        for options in ("ro,wo", "lost=1", "wo,lost", "topic=A", "topic=", "topic=a/b", "topic=.all", "bus=..", "bus=", "ro=1"):
            with self.subTest(options):
                self.fails(f"ocre create -D /x=messages,{options} cli",
                           "Failed to create container: ")

    def test_same_topic_twice(self):
        # Each open file has its own queue, also in the same container
        lines = "line 000001\nline 000002\n"
        self.assertEqual(lines * 2, self.ok(
            "ocre run -D /a=messages,topic=x,ro -D /b=messages cli open /a open /b/x "
            "send /b/x 2 next /a 2 next /b/x 2"))
        self.assertEqual(lines * 2, self.ok(
            "ocre run -D /a=messages,topic=x -D /b=messages,topic=x cli open /a open /b "
            "send /a 2 next /a 2 next /b 2"))

    def test_all_topics(self):
        self.start(
            "log", "-D /bus=messages,ro cli open /bus/.all out ready next /bus/.all 4")
        # This is not a topic, and nobody has one open
        self.assertEqual([], self.topics())
        # These topics are newer
        self.start(
            "one", "-D /in=messages,topic=a cli open /in out ready next /in 2")
        self.send("/bus=messages", "write /bus/a 1", "write /bus/b 2")
        self.send("/bus=messages,bus=other", "write /bus/a 0")
        self.send("/out=messages,topic=c,wo", "write /out 3")
        self.send("/out=messages,topic=a,wo", "write /out 4")
        self.assertReceived("a\n1\nb\n2\nc\n3\na\n4\n", "log")
        self.assertReceived("1\n4\n", "one")
        # It can only be read, and only with the whole bus
        for arguments in ("-D /bus=messages cli write /bus/.all 1",
                          "-D /bus/a=messages,topic=a cli open /bus/.all",
                          "-D /bus/a=messages,topic=a cli open /bus/a/.all",
                          "-D /bus/a=messages,topic=a cli open /bus/a/../.all"):
            with self.subTest(arguments):
                self.assertEqual(("", "104\n"), self.run_and_wait(arguments))


class Stream(TestCase):
    """The driver of the virtual files that connects two containers"""

    SERVER = "-D /s=stream,name=a,server"
    CLIENT = "-D /c=stream,name=a"
    # A server can wait for this before it accepts a client, so that the order does not depend on the time
    GO = "-D /go=messages,topic=go"
    LINES = "".join(f"line {n:06}\n" for n in range(1, 501))

    def start(self, name, arguments):
        """Start a container in the background. It has to write "ready" when it has its files open."""
        self.ok(f"ocre run -d -n {name} {arguments}")
        self.wait_for_log(name, "ready\n")

    def go(self):
        self.ok("ocre run --rm -D /go=messages,topic=go cli write /go go")

    def assertEnds(self, expected, name):
        """The container ends without an error. It wrote "ready", and then this."""
        self.assertEqual("0\n", self.ok(f"ocre wait {name}"))
        self.assertEqual("ready\n" + expected, self.ok(f"ocre logs {name}"))

    def assertRefused(self, arguments):
        self.assertEqual(("", "104\n"), self.run_and_wait(arguments))

    def test_several_clients(self):
        # The server has both connections at the same time, and answers the last one first
        self.start(
            "server", f"{self.SERVER} cli open /s out ready serve /s 2")
        self.start(
            "one", f"{self.CLIENT} cli connect /c put /c 1 out ready finish /c")
        self.assertEqual("2\nend\n", self.ok(
            f"ocre run --rm {self.CLIENT} cli connect /c put /c 2 finish /c"))
        self.assertEnds("1\nend\n", "one")
        self.assertEnds("", "server")

    def test_nothing_is_lost(self):
        # More than the buffers can hold, in both directions
        self.start(
            "one", f"{self.SERVER} cli open /s out ready accept /s x pump x 500")
        self.assertEqual(self.LINES + "end\n", self.ok(
            f"ocre run --rm {self.CLIENT} cli connect /c finish /c"))
        self.assertEnds("", "one")
        self.start(
            "two", f"{self.SERVER} cli open /s out ready accept /s x finish x")
        self.assertEqual("", self.ok(
            f"ocre run --rm {self.CLIENT} cli connect /c pump /c 300"))
        self.assertEnds(self.LINES[:300 * 12] + "end\n", "two")

    def test_pause(self):
        self.start(
            "server", f"{self.SERVER} cli open /s out ready accept /s x pump x 1000")
        self.start(
            "client", f"{self.CLIENT} cli connect /c out ready wait")
        # The server waits, and nobody else notices it
        self.ok("ocre pause client")
        first.wait(0.5)
        self.assertStatus("RUNNING", "server")
        self.ok("ocre unpause client")
        self.ok("ocre kill client")
        # Now nobody will ever read the rest
        self.assertEqual("100\n", self.ok("ocre wait server"))

    def test_paused_server(self):
        self.start(
            "server", f"{self.SERVER} cli open /s out ready accept /s x finish x")
        self.ok("ocre pause server")
        # It still listens. This client does not have to wait for it.
        self.assertEqual("", self.ok(
            f"ocre run --rm {self.CLIENT} cli connect /c put /c 1"))
        self.ok("ocre unpause server")
        self.assertEnds("1\nend\n", "server")

    def test_not_read(self):
        # This has to be the same everywhere, also with packets
        for packet in ("", ",packet"):
            with self.subTest(packet):
                self.start("server", f"{self.SERVER}{packet} {self.GO} cli open /s await /go "
                           "accept /s x put x rest")
                self.start(
                    "client", f"{self.CLIENT}{packet} cli connect /c put /c question out ready finish /c")
                self.go()
                self.assertEnds("rest\nerror 15\nend\n", "client")
                self.assertEnds("", "server")
                self.ok("ocre rm server")
                self.ok("ocre rm client")

    def test_not_accepted(self):
        self.start(
            "server", f"{self.SERVER} {self.GO} cli open /s await /go")
        self.start(
            "client", f"{self.CLIENT} cli connect /c out ready finish /c")
        self.go()
        self.assertEnds("error 15\nend\n", "client")

    def test_packet(self):
        # The server only reads one of them
        self.start("server", f"{self.SERVER},packet {self.GO} cli open /s await /go "
                   "accept /s x next x 1")
        self.assertEqual("", self.ok(
            f"ocre run --rm {self.CLIENT},packet cli connect /c put /c 1 put /c 2"))
        # Both sides need the option
        self.assertRefused(f"{self.CLIENT} cli connect /c")
        self.go()
        self.assertEnds("1\n", "server")

    def test_who_can_connect(self):
        self.assertRefused(f"{self.CLIENT} cli connect /c")
        # It is not enough that the container runs
        self.start("server", f"{self.SERVER} {self.GO} cli await /go "
                   "open /s out listening accept /s x")
        self.assertRefused(f"{self.CLIENT} cli connect /c")
        self.go()
        self.wait_for_log("server", "ready\nlistening\n")
        self.assertRefused(f"{self.SERVER} cli open /s")
        self.assertRefused("-D /c=stream,name=b cli connect /c")
        self.assertRefused("-D /c=stream,name=a,bus=other cli connect /c")
        for path in ("/c/../a", "/c/a", "/c/.."):
            with self.subTest(path):
                self.assertRefused(
                    f"-D /c=stream,name=b cli connect {path}")
        self.assertEqual("", self.ok(
            "ocre run --rm -D /c=stream,name=a,bus=default cli connect /c"))
        self.assertEnds("listening\n", "server")

    @needs("has_other_context")
    def test_other_context(self):
        self.start(
            "server", f"{self.SERVER} cli open /s out ready accept /s x finish x")
        with target.other_context() as other:
            # Nobody listens there, so the program ends with an error
            self.assertEqual(("", False), first.run(
                f"{other} run --rm {self.CLIENT} cli connect /c out connected"))
        self.assertEqual("", self.ok(
            f"ocre run --rm {self.CLIENT} cli connect /c put /c 1"))
        self.assertEnds("1\nend\n", "server")

    def check_killed_server(self, kill):
        self.start(
            "killed", f"{self.SERVER} cli open /s out ready accept /s x put x 1 wait")
        self.ok(f"ocre run -d -n client {self.CLIENT} cli connect /c next /c 1 "
                "out ready finish /c")
        self.wait_for_log("client", "1\nready\n")
        kill()
        self.assertEqual("137\n", self.ok("ocre wait killed"))
        self.assertRefused(f"{self.CLIENT} cli connect /c")
        self.assertEqual("0\n", self.ok("ocre wait client"))
        self.assertEqual("1\nready\nend\n", self.ok("ocre logs client"))
        # It can start again
        self.ok("ocre start killed")
        self.wait_for_log("killed", "ready\n")
        self.assertEqual("1\n", self.ok(
            f"ocre run --rm {self.CLIENT} cli connect /c next /c 1"))

    def test_killed_server(self):
        self.check_killed_server(lambda: self.ok("ocre kill killed"))

    @needs("can_signal_processes")
    def test_crashed_server(self):
        # Its process cannot do anything before it ends
        processes = {}

        def start(name, arguments, start=self.start):
            before = set(target.container_processes())
            start(name, arguments)
            processes[name] = set(target.container_processes()) - before

        self.start = start
        self.check_killed_server(
            lambda: target.send_signal(signal.SIGKILL, processes["killed"]))

    def test_full_queue(self):
        # Four clients wait for accept(). The next one waits in open(), and all that ends a container also ends this.
        self.start(
            "server", f"{self.SERVER} {self.GO} cli open /s await /go accept /s x wait")
        self.start("full", f"{self.CLIENT} cli connect /c connect /c connect /c connect /c "
                   "out ready wait")
        waiting = self.CLIENT + \
            " cli on-stop continue out ready connect /c out connected"
        for command, status in (("stop", "104\n"), ("kill", "137\n")):
            with self.subTest(command):
                self.start("c", waiting)
                self.ok("ocre pause c")
                self.ok("ocre unpause c")
                first.wait(0.5)
                self.assertStatus("RUNNING", "c")
                start = time.monotonic()
                self.ok(f"ocre {command} c")
                self.assertEqual(status, self.ok("ocre wait c"))
                self.assertLess(time.monotonic() - start, 5)
                self.assertNotIn("connected", self.ok("ocre logs c"))
                self.ok("ocre rm c")
        self.start("c", waiting)
        self.go()
        self.assertEnds("connected\n", "c")

    def test_stop(self):
        for name, arguments in (
                ("server",
                 f"{self.SERVER} cli on-stop continue open /s out ready accept /s x accept /s y"),
                ("client", f"{self.CLIENT} cli on-stop continue connect /c out ready next /c 1")):
            self.start(name, arguments)
        for name, status in (("client", "107\n"), ("server", "108\n")):
            start = time.monotonic()
            self.ok(f"ocre stop {name}")
            self.assertEqual(status, self.ok(f"ocre wait {name}"))
            self.assertLess(time.monotonic() - start, 5)

    def test_invalid_options(self):
        for options in ("", ",server", ",name=", ",name=A", ",name=.a", ",name=a/b", ",name=a,bus=..",
                        ",name=a,bus=", ",name=a,server=1", ",name=a,packet=1", ",name=a,ro"):
            with self.subTest(options):
                self.fails(f"ocre create -D /x=stream{options} cli",
                           "Failed to create container: ")


class Pipe(TestCase):
    """The driver of the virtual files that connects exactly two containers"""

    PIPE = "-D /p=pipe,name=a"
    LINES = Stream.LINES

    def start(self, name, arguments, log="ready\n"):
        """Start a container in the background, and wait until it has written this"""
        self.ok(f"ocre run -d -n {name} {arguments}")
        self.wait_for_log(name, log)

    def assertEnds(self, expected, name):
        """The container ends without an error. It wrote "ready", and then this."""
        self.assertEqual("0\n", self.ok(f"ocre wait {name}"))
        self.assertEqual("ready\n" + expected, self.ok(f"ocre logs {name}"))

    def assertRefused(self, arguments):
        self.assertEqual(("", "104\n"), self.run_and_wait(arguments))

    def test_both_sides(self):
        # The first one does not wait for the second one to open it, and to write
        self.start(
            "first", f"{self.PIPE} cli connect /p put /p 1 shut /p out ready finish /p")
        self.assertEqual("1\nend\n", self.ok(
            f"ocre run --rm {self.PIPE} cli connect /p put /p 2 shut /p finish /p"))
        self.assertEnds("2\nend\n", "first")

    def test_nothing_is_lost(self):
        # More than the buffers can hold, in both directions
        self.start(
            "one", f"{self.PIPE} cli connect /p out ready pump /p 500 shut /p finish /p")
        # The first one waits until this one has read everything
        self.assertEqual(self.LINES + "end\n", self.ok(
            f"ocre run --rm {self.PIPE} cli connect /p finish /p"))
        self.assertEnds("end\n", "one")
        self.start(
            "two", f"{self.PIPE} cli connect /p out ready finish /p")
        self.assertEqual("", self.ok(
            f"ocre run --rm {self.PIPE} cli connect /p pump /p 300"))
        self.assertEnds(self.LINES[:300 * 12] + "end\n", "two")

    def test_pause(self):
        self.start(
            "paused", f"{self.PIPE} cli connect /p out ready finish /p")
        self.ok("ocre pause paused")
        # It still has its side
        self.start(
            "other", f"{self.PIPE} cli connect /p out ready pump /p 300 shut /p finish /p")
        self.assertRefused(f"{self.PIPE} cli connect /p")
        self.ok("ocre unpause paused")
        self.assertEnds("end\n", "other")
        self.assertEnds(self.LINES[:300 * 12] + "end\n", "paused")

    def test_not_read(self):
        # There is no error for what the other side did not read, on all the systems
        for packet in ("", ",packet"):
            with self.subTest(packet):
                self.start(
                    "c", f"{self.PIPE}{packet} cli connect /p put /p question out ready finish /p")
                self.assertEqual("", self.ok(
                    f"ocre run --rm {self.PIPE}{packet} cli connect /p put /p answer"))
                self.assertEnds("answer\nend\n", "c")
                self.ok("ocre rm c")

    def test_packet(self):
        self.start(
            "first", f"{self.PIPE},packet cli connect /p put /p 1 put /p 2 out ready wait")
        # Both sides need the option
        self.assertRefused(f"{self.PIPE} cli connect /p")
        self.assertEqual("1\n", self.ok(
            f"ocre run --rm {self.PIPE},packet cli connect /p next /p 1"))

    def test_one_direction(self):
        self.start(
            "reader", f"{self.PIPE},ro cli open /p out ready finish /p")
        self.assertRefused(f"{self.PIPE},ro cli connect /p")
        self.assertRefused(f"{self.PIPE},wo cli connect /p")
        self.assertRefused(f"{self.PIPE},wo cli open /p")
        self.assertEqual("", self.ok(
            f"ocre run --rm {self.PIPE},wo cli send /p 3"))
        self.assertEnds(self.LINES[:3 * 12] + "end\n", "reader")

    def test_who_can_connect(self):
        self.start(
            "first", f"{self.PIPE} cli connect /p out ready next /p 1")
        # These are other pipes, and there is nobody on the other side. So what they write is lost.
        for device in ("/p=pipe,name=b", "/p=pipe,name=a,bus=other"):
            with self.subTest(device):
                self.assertEqual("", self.ok(
                    f"ocre run --rm -D {device} cli connect /p put /p 0"))
        for path in ("/p/a", "/p/.."):
            with self.subTest(path):
                self.assertRefused(f"{self.PIPE} cli connect {path}")
        self.assertEqual("", self.ok(
            "ocre run --rm -D /p=pipe,name=a,bus=default cli connect /p put /p 1"))
        self.assertEnds("1\n", "first")

    def test_third(self):
        for name in ("one", "two"):
            self.start(name, f"{self.PIPE} cli connect /p out ready wait")
        self.assertRefused(f"{self.PIPE} cli connect /p")
        self.assertRefused(f"{self.PIPE},ro cli open /p")

    @needs("has_other_context")
    def test_other_context(self):
        self.start(
            "c", f"{self.PIPE} cli connect /p out ready next /p 1")
        with target.other_context() as other:
            self.assertEqual("", self.ok(
                f"{other} run --rm {self.PIPE} cli connect /p put /p 0"))
        self.assertEqual("", self.ok(
            f"ocre run --rm {self.PIPE} cli connect /p put /p 1"))
        self.assertEnds("1\n", "c")

    def check_killed(self, kill):
        self.start(
            "killed", f"{self.PIPE} cli connect /p put /p 1 out ready wait")
        self.start("c", f"{self.PIPE} cli connect /p next /p 1 out ready finish /p",
                   "1\nready\n")
        kill()
        self.assertEqual("137\n", self.ok("ocre wait killed"))
        self.assertEqual("0\n", self.ok("ocre wait c"))
        self.assertEqual("1\nready\nend\n", self.ok("ocre logs c"))
        # Both can start again
        self.ok("ocre start killed")
        self.wait_for_log("killed", "ready\n")
        self.ok("ocre start c")
        self.wait_for_log("c", "1\nready\n")

    def test_killed(self):
        self.check_killed(lambda: self.ok("ocre kill killed"))

    @needs("can_signal_processes")
    def test_crashed(self):
        # Its process cannot do anything before it ends
        processes = {}

        def start(name, arguments, log="ready\n", start=self.start):
            before = set(target.container_processes())
            start(name, arguments, log)
            processes[name] = set(target.container_processes()) - before

        self.start = start
        self.check_killed(
            lambda: target.send_signal(signal.SIGKILL, processes["killed"]))

    def test_stop(self):
        self.start(
            "c", f"{self.PIPE} cli on-stop continue connect /p out ready next /p 1")
        start = time.monotonic()
        self.ok("ocre stop c")
        self.assertEqual("107\n", self.ok("ocre wait c"))
        self.assertLess(time.monotonic() - start, 5)

    def test_invalid_options(self):
        for options in ("", ",ro", ",name=", ",name=A", ",name=a/b", ",name=a,bus=..", ",name=a,packet=1",
                        ",name=a,ro=1", ",name=a,ro,wo", ",name=a,server"):
            with self.subTest(options):
                self.fails(f"ocre create -D /x=pipe{options} cli",
                           "Failed to create container: ")


class Restart(TestCase):
    """Policies to start a container again"""

    def runs(self):
        return self.ok("ocre logs c").count("again\n")

    def wait_for_runs(self, count):
        for _ in range(100):
            if self.runs() >= count:
                return
            first.wait(0.1)
        self.fail(f"It only started {self.runs()} times")

    def test_maximum(self):
        start = time.monotonic()
        self.ok("ocre run -d -n c --restart on-failure:2 cli out again exit 3")
        # This continues until it does not start again
        self.assertEqual("again\n" * 3, self.ok("ocre logs -f c", timeout=30))
        # It waits for 100 ms, and then for 200 ms
        self.assertGreater(time.monotonic() - start, 0.3)
        self.assertEqual("3\n", self.ok("ocre wait c"))

    def test_created(self):
        # The policy is only for after the first start, which the user does
        self.ok("ocre create -d -n c --restart always cli out again")
        first.wait(1)
        self.assertStatus("CREATED", "c")
        self.ok("ocre start c")
        self.wait_for_runs(3)

    def test_failures(self):
        self.ok("ocre run -d -n c --restart on-failure cli out again trap")
        self.wait_for_runs(3)
        self.ok("ocre kill c")
        self.ok("ocre rm c")
        # This is not a failure
        self.ok("ocre run -d -n c --restart on-failure cli out again")
        self.assertEqual("again\n", self.ok("ocre logs -f c"))
        self.assertEqual(1, self.runs())

    @needs("can_signal_processes")
    def test_crash(self):
        # As with an error in the runtime engine. SIGALRM has the number 14, and nobody else uses it here.
        for options, runs, status in (("", 1, "142\n"), ("--restart on-failure:1", 2, None)):
            with self.subTest(options):
                self.ok(f"ocre run -d -n c {options} cli out again wait")
                self.wait_for_runs(1)
                target.send_signal(
                    signal.SIGALRM, target.container_processes())
                self.wait_for_runs(runs)
                if status:
                    self.assertEqual(status, self.ok("ocre wait c"))
                else:
                    self.assertStatus("RUNNING", "c")
                    self.ok("ocre kill c")
                self.ok("ocre rm c")

    @needs("can_signal_processes")
    def test_crash_when_not_detached(self):
        # It has run, so this is how it ended, and not a failure to start
        second.start_command("ocre run -n c cli out again wait")
        second.expect("again\n")
        # The program can write this just before its process tells that it has started
        self.wait_until_running()
        target.send_signal(signal.SIGALRM, target.container_processes())
        self.assertEqual("", second.finish_command()[0])
        self.assertEqual(142, second.status)
        self.assertStatus("EXITED", "c")
        self.assertEqual("142\n", self.ok("ocre wait c"))

    def test_always(self):
        for policy in ("always", "unless-stopped"):
            with self.subTest(policy):
                self.ok(
                    f"ocre run -d -n c --restart {policy} cli out again")
                self.wait_for_runs(3)
                # It runs, or it waits for the next start. The test cannot know it, and both are the same for these
                # commands. The unit tests of the library and test_daemonless stop the clock to look at the second one.
                self.assertEqual("0\n", self.ok("ocre wait c"))
                self.ok("ocre kill c")
                self.ok("ocre wait c")
                self.assertStatus("STOPPED", "c")
                runs = self.runs()
                first.wait(1.5)
                self.assertEqual(runs, self.runs())
                self.refuses(
                    "ocre kill c", "Failed to kill container: Container 'c' is not running")
                # Until the user starts it
                self.ok("ocre start c")
                self.wait_for_runs(2)
                self.ok("ocre kill c")
                self.ok("ocre rm c")

    def test_no(self):
        self.ok("ocre run -d -n c --restart no cli out again exit 1")
        self.ok("ocre wait c")
        first.wait(0.5)
        self.assertEqual(1, self.runs())

    def test_ctrl_c(self):
        self.ok("ocre run -d -n c --restart always cli out again tick")
        first.start_command("ocre attach c")
        first.expect("tick ")
        first.type(CTRL_C)
        first.finish_command()
        first.wait(0.5)
        self.assertStatus("STOPPED", "c")
        self.assertEqual(1, self.runs())

    def test_invalid(self):
        together = "Only a detached container that is not automatically removed can have a restart policy"
        invalid = "Invalid restart policy '{}'. Valid are no, on-failure[:MAX_RETRIES], always and unless-stopped"
        for options, message in (
                ("--restart always", together),
                ("-d --rm --restart always", together),
                ("--rm --restart unless-stopped", together),
                ("-d --restart on-failure --rm", together),
                ("-d --restart on-failure:x", invalid.format("on-failure:x")),
                ("-d --restart on-failure:-1", invalid.format("on-failure:-1")),
                ("-d --restart always:1", invalid.format("always:1")),
                ("-d --restart nothing", invalid.format("nothing"))):
            for command in ("create", "run"):
                with self.subTest(options, command=command):
                    self.refuses(f"ocre {command} -n c {options} cli",
                                 f"Failed to create container: {message}")
                    self.assertNotIn("c", self.containers())
        # This is the same as without it
        self.assertEqual("hello\n", self.ok(
            "ocre run --rm --restart no cli out hello"))


class Logs(TestCase):
    def test_logs(self):
        self.ok("ocre create -d -n c cli out one err two out three")
        self.assertEqual("", self.ok("ocre logs c"))
        # Only since it was last started
        for _ in range(2):
            self.ok("ocre start c")
            self.ok("ocre wait c")
            self.assertEqual(["one", "three", "two"], sorted(
                self.ok("ocre logs c").splitlines()))
        # There is nothing to wait for
        self.assertEqual(self.ok("ocre logs c"), self.ok("ocre logs -f c"))

    @needs("has_engine_messages_in_log")
    def test_errors(self):
        # The runtime engine tells what went wrong, also if this is right after the start
        for _ in range(10):
            self.ok("ocre run -d -n c cli out before trap")
            self.assertEqual("134\n", self.ok("ocre wait c"))
            self.assertEqual("before\n", self.ok("ocre logs c 2> /dev/null"))
            self.assertIn("unreachable", self.ok("ocre logs c > /dev/null"))
            self.ok("ocre rm c")

    def test_not_detached(self):
        self.ok("ocre run -n c cli out hello")
        self.assertEqual("hello\n", self.ok("ocre logs c"))

    def test_limit(self):
        # Each line has 12 characters
        count = target.log_size // 12 * 2
        self.ok(f"ocre run -d -n c cli repeat {count}", timeout=60)
        self.ok("ocre wait c", timeout=60)
        if target.log_size > 100000:
            # Too much to look at all of it
            size, start, end = self.ok("ocre logs c > logs.txt; wc -c < logs.txt; head -n 2 logs.txt | tail -n 1; "
                                       "tail -n 1 logs.txt; rm logs.txt").splitlines()
        else:
            output = self.ok("ocre logs c")
            size, start, end = len(output), output.splitlines()[
                1], output.splitlines()[-1]
        # Only the end is still there. The log can be only half full, and each block has 8 more bytes. If each line is a
        # block, then 12 of 20 bytes are text, which is 30% of the size.
        self.assertLessEqual(int(size), target.log_size)
        self.assertGreater(int(size), target.log_size // 4)
        self.assertGreater(start, "line 000100")
        self.assertEqual(f"line {count:06}", end)

    @needs("has_redirection")
    def test_streams(self):
        self.ok("ocre run -d -n c cli out one err two")
        self.ok("ocre wait c")
        self.assertEqual("one\n", self.ok("ocre logs c 2> /dev/null"))
        self.assertEqual("two\n", self.ok("ocre logs c > /dev/null"))

    @needs("has_redirection")
    @needs("has_test_options")
    def test_reader_gone(self):
        self.ok("ocre run -d -n c cli repeat 50000", timeout=60)
        self.ok("ocre wait c", timeout=60)
        # Who only wants the beginning does not get a message
        self.assertEqual(1, self.ok("ocre logs c | head -n 1").count("\n"))
        # Also not later, when the shell already waits for the next command
        first.start_command("ocre logs c | head -n 1")
        first.expect(first.prompt)
        first.wait(0.5)
        self.assertEqual("", first.screen)

    @needs("has_two_terminals")
    def test_follow(self):
        self.ok("ocre run -d -n c cli tick")
        first.start_command("ocre logs -f c")
        second.start_command("ocre logs -f c")
        for terminal in (first, second):
            terminal.expect("tick 001\n")
            terminal.expect("tick 005\n")
        # This only stops one of them
        first.type(CTRL_C)
        first.finish_command()
        self.assertStatus("RUNNING", "c")
        # The other one ends together with the container
        self.ok("ocre kill c")
        self.assertTrue(second.finish_command()[1])


class Crash(TestCase):
    """Everything ends at any moment, as if the system crashed or lost its power"""

    def crash(self, open_second=True):
        global first, second
        first, second = target.crash(first, second)
        if open_second:
            self.open_second()

    @needs("can_crash")
    def test_containers(self):
        self.ok("ocre create -n created cli")
        self.ok("ocre run -d -n c cli out hello wait")
        self.ok("ocre run --rm -v data:/data cli write /data/a.txt hello")
        before = self.images()
        for _ in range(2):
            self.crash()
            self.assertEqual(before, self.images())
            self.assertEqual("hello\n", self.ok(
                "ocre run --rm -v data:/data cli read /data/a.txt"))
            self.assertStatus("CREATED", "created")
            if target.keeps_results:
                self.assertStatus("EXITED", "c")
                self.assertEqual("137\n", self.ok("ocre wait c"))
            else:
                self.assertStatus("CREATED", "c")
            self.ok("ocre start c")
            self.assertStatus("RUNNING", "c")
            self.wait_for_log("c", "hello\n")

    def shut_down(self):
        global first, second
        first, second = target.shut_down(first, second)

    def assertRunning(self, names):
        self.assertEqual(sorted(names), sorted(
            name for name, (status, _) in self.containers().items() if status == "RUNNING"))

    def check_start_at_boot(self, end, status):
        self.ok("ocre create -d -n created --restart always cli wait")
        for policy in ("no", "on-failure", "always", "unless-stopped"):
            for name in (policy, f"killed-{policy}"):
                self.ok(f"ocre run -d -n {name} --restart {policy} "
                        "cli out hello wait")
                self.wait_for_log(name, "hello\n")
                if name != policy:
                    self.ok(f"ocre kill {name}")
        # Somebody who only looks at a container does not stop it
        second.start_command("ocre attach unless-stopped")
        second.expect("Ctrl-C kills it.\n")
        end()
        self.assertRunning(["always", "killed-always", "unless-stopped"])
        self.assertStatus("CREATED", "created")
        self.assertEqual(status, self.ok("ocre wait no"))
        # The user did not start it, so this shows what happened before
        self.wait_for_log("always", "hello\nhello\n")
        self.wait_for_log("no", "hello\n")
        # The last thing that the user wants is what counts
        self.ok("ocre kill unless-stopped")
        self.ok("ocre start killed-unless-stopped")
        end()
        self.assertRunning(
            ["always", "killed-always", "killed-unless-stopped"])

    def crash_and_wait(self, expected):
        """Returns when the containers that have to start are running"""
        self.crash(open_second=False)
        if target.is_faster_than_start:
            # Until then, the user can remove a container that resets the device each time
            self.assertRunning([])
        else:
            self.wait_for_log("removed", "hello\n")
            self.ok("ocre kill removed")
        self.ok("ocre rm removed")
        for _ in range(50):
            if "RUNNING" in (status for status, _ in self.containers().values()):
                break
            first.wait(0.2)
        first.wait(1)
        self.assertRunning(expected)
        for name in expected:
            # The log of the last time is gone
            self.wait_for_log(name, "hello\n")
        self.open_second()

    @needs("start_delay")
    def test_start_after_reset(self):
        self.ok("ocre create -d -n created --restart always cli wait")
        # The number of containers is limited by the files that Zephyr can open
        for name, policy in (("no", "no"), ("always", "always"), ("killed-always", "always"),
                             ("unless-stopped", "unless-stopped"), ("killed-unless-stopped", "unless-stopped")):
            self.ok(f"ocre run -d -n {name} --restart {policy} "
                    "cli out hello wait")
            if name.startswith("killed"):
                self.ok(f"ocre kill {name}")
        self.ok("ocre run -d -n files --restart always -v data:/data "
                "cli write /data/a.txt text out hello wait")
        self.wait_for_log("files", "hello\n")
        self.ok("ocre run -d --rm -n gone cli wait")
        for i in range(2):
            self.ok(
                "ocre run -d -n removed --restart always cli out hello wait")
            unless_stopped = "killed-unless-stopped" if i else "unless-stopped"
            self.crash_and_wait(
                ["always", "files", "killed-always", unless_stopped])
            self.assertEqual({"created", "no", "always", "killed-always", "unless-stopped",
                              "killed-unless-stopped", "files"}, set(self.containers()))
            for name in ("created", "no"):
                self.assertStatus("CREATED", name)
            self.assertEqual("text\n", self.ok(
                "ocre run --rm -v data:/data cli read /data/a.txt"))
            # The last thing that the user wants is what counts
            if not i:
                self.ok("ocre kill unless-stopped")
                self.ok("ocre start killed-unless-stopped")
        # One without a policy is like a new one
        self.ok("ocre start no")
        self.wait_for_log("no", "hello\n")

    @needs("start_delay")
    def test_settings_after_reset(self):
        self.ok("ocre run -d -i -n input cli cat")
        self.ok("ocre create -n all -e A=B -k filesystem cli env args read /a.txt")
        self.ok("ocre start all")
        expected = self.ok("ocre logs all")
        self.assertIn("A=B\n", expected)
        self.crash()
        self.ok("ocre start all")
        self.assertEqual(expected, self.ok("ocre logs all"))
        self.ok("ocre start input")
        first.start_command("ocre attach input")
        first.type("hello\r")
        first.expect("hello\nhello\n")
        first.type(CTRL_C)
        first.finish_command()

    @needs("flash_file")
    def test_flash_writes(self):
        def content():
            with open(target.flash_file, "rb") as f:
                return hashlib.sha256(f.read()).hexdigest()
        self.ok("ocre create -d -n always --restart always cli out hello")
        self.ok(
            "ocre create -d -n failure --restart on-failure cli out hello exit 1")
        created = content()
        self.ok("ocre start always")
        started = content()
        # So this test can see a write
        self.assertNotEqual(created, started)
        self.ok("ocre start failure")
        for name in ("always", "failure"):
            for _ in range(100):
                if self.ok(f"ocre logs {name}").count("hello\n") >= 4:
                    break
                first.wait(0.1)
            else:
                self.fail(f"{name} does not start again")
        self.ok("ocre run --rm cli out hello")
        self.ok("ocre run -d --rm cli out hello")
        # The user has already wanted this before
        self.ok("ocre kill always")
        self.ok("ocre start always")
        self.assertEqual(started, content())

    @needs("can_crash")
    @needs("has_shutdown")
    def test_start_at_boot(self):
        self.check_start_at_boot(self.crash, "137\n")

    @needs("can_crash")
    @needs("has_shutdown")
    def test_start_at_boot_after_shutdown(self):
        self.check_start_at_boot(self.shut_down, "143\n")

    @needs("can_crash")
    @needs("has_shutdown")
    def test_shutdown_lets_containers_finish(self):
        self.ok("ocre run -d -n clean cli "
                "on-stop continue out ready wait out goodbye exit 3")
        self.ok("ocre run -d -n other cli "
                "on-stop continue out ready wait out goodbye exit 4")
        self.ok("ocre run -d -n slow --restart always cli "
                "on-stop ignore out ready wait")
        for name in ("clean", "other", "slow"):
            self.wait_for_log(name, "ready\n")
        self.shut_down()
        # The handler runs only once, although the system sends the signal to all the processes
        for name, status in (("clean", "3\n"), ("other", "4\n")):
            self.assertEqual(status, self.ok(f"ocre wait {name}"))
            self.assertEqual("ready\nstopping\ngoodbye\n",
                             self.ok(f"ocre logs {name}"))
        # It took too long, so it was killed. This does not change what the user wants.
        self.assertRunning(["slow"])

    @needs("can_crash")
    @needs("has_shutdown")
    def test_shutdown_between_two_starts(self):
        for policy in ("always", "unless-stopped"):
            self.ok(
                f"ocre run -d -n {policy} --restart {policy} cli out again")
        # Most of the time, they are waiting to start again
        first.wait(1)
        self.shut_down()
        for name in ("always", "unless-stopped"):
            runs = self.ok(f"ocre logs {name}").count("again\n")
            for _ in range(100):
                if self.ok(f"ocre logs {name}").count("again\n") >= runs + 2:
                    break
                first.wait(0.1)
            else:
                self.fail(f"'{name}' does not run anymore")

    @needs("can_crash")
    @needs("has_network")
    def test_pull(self):
        before = self.images()
        server.slow_started.clear()
        first.start_command(f"ocre load {server.url('slow.tar')}")
        self.assertTrue(server.slow_started.wait(20),
                        "There is no download")
        # What it has received until now can be in the storage
        first.wait(2)
        self.assertNotIn(first.prompt, first.screen)
        self.crash()
        # There is no image that looks fine, but is not
        self.assertEqual(before, self.images())
        self.ok(f"ocre load -t slow {server.url('cli.tar')}")
        self.assertEqual("hello\n", self.ok(
            "ocre run --rm slow out hello"))
        self.ok("ocre image rm slow")


class Input(TestCase):
    """What the user types is for the container, if it is not detached"""

    def test_lines(self):
        for terminal in filter(None, (first, second)):
            for command in ("ocre run -i -n c cli out ready cat out end", "ocre start c"):
                with self.subTest(command, terminal="first" if terminal is first else "second"):
                    terminal.start_command(command)
                    terminal.expect("ready\n")
                    terminal.type("helo\x7flo\r")
                    terminal.expect("hello\n")
                    # In a line, it only sends what is already there. At the start of a line, it is the end.
                    terminal.type("wor\x04")
                    terminal.expect("wor" * (1 + target.has_echo))
                    terminal.type("\x04")
                    terminal.expect("end\n")
                    self.assertTrue(terminal.finish_command()[1])
                    self.assertEqual("ready\nhello\nworend\n",
                                     self.ok("ocre logs c", terminal))
            self.ok("ocre rm c")

    def paste(self, lines, terminal, other, before=""):
        size = len(lines)
        if terminal is first and target.console_size and not target.remote_address:
            size = target.console_size
        for i in range(0, len(lines), size):
            terminal.type(lines[i:i + size].replace("\n", "\r"))
            if size < len(lines):
                self.wait_for_log("c", before + lines[:i + size], other)

    @needs("has_two_terminals")
    def test_paste(self):
        # Much more than what waits in memory for a container. It reads, so it gets all of it.
        lines = "".join(f"{i:059}\n" for i in range(50))
        for terminal, other in ((first, second), (second, first)):
            with self.subTest("run", terminal="first" if terminal is first else "second"):
                terminal.start_command("ocre run -n c cli out ready cat")
                # Before this, the other terminal does not find the container
                terminal.expect("ready\n")
                self.paste(lines, terminal, other, "ready\n")
                terminal.type("\x04")
                self.assertTrue(terminal.finish_command()[1])
                self.assertEqual(f"ready\n{lines}",
                                 self.ok("ocre logs c", terminal))
            self.ok("ocre rm c")
            with self.subTest("attach", terminal="first" if terminal is first else "second"):
                self.ok("ocre run -d -i -n c cli cat", terminal)
                terminal.start_command("ocre attach c")
                terminal.expect("Ctrl-C kills it.\n")
                terminal.wait(0.3)
                self.paste(lines, terminal, other)
                terminal.type("\x04")
                self.assertTrue(terminal.finish_command()[1])
                self.assertEqual(lines, self.ok("ocre logs c", terminal))
            self.ok("ocre rm c")

    def test_next_command(self):
        # The container does not read, and ends. So what was typed in the meantime is for the shell. With the remote
        # control, the command reads it too early. The documentation says how to prevent this.
        nothing = " < /dev/null" if target.remote_address else ""
        commands = [
            f"ocre run --rm cli out {text} exit 0" for text in ("one", "two")]
        with first.paused():
            first.start_command(commands[0] + nothing)
            first.type(f"{commands[1]}\r")
        first.expect("one\n")
        first.expect(first.prompt)
        first.expect("two\n")
        first.command = commands[1]
        self.assertTrue(first.finish_command()[1])

    @needs("has_two_terminals")
    def test_container_does_not_read(self):
        # Each system keeps so much for it. Nobody else has to wait, and neither has Ctrl-C.
        for command in ("ocre run -n c cli out ready wait", "ocre start c"):
            with self.subTest(command):
                second.start_command(command)
                second.expect("ready\n")
                for _ in range(12):
                    second.type("x" * 59 + "\r")
                self.assertEqual("hello\n", self.ok(
                    "ocre run --rm cli out hello"))
                second.type(CTRL_C)
                self.assertFalse(second.finish_command()[1])
                self.assertEqual("137\n", self.ok("ocre wait c"))


class Pipes(TestCase):
    """The input and output of the command, with other programs"""

    @needs("has_redirection")
    @needs("has_test_options")
    def test_large_output(self):
        # Nothing is lost, even if it is slow to read, and more than what the log keeps
        self.ok(f"seq {target.log_size // 3} > large.txt")
        slow = target.group(first, "sleep 1", "cat")
        first.run(
            f"cat large.txt | ocre run -n c cli cat | {slow} > output.txt")
        self.ok("cmp large.txt output.txt")
        # The log has the end of it
        self.ok("ocre logs c > logs.txt")
        size = target.file_size(first, "logs.txt")
        self.assertGreater(size, target.log_size // 3)
        self.assertLessEqual(size, target.log_size)
        self.ok(f"tail -c {size} large.txt > end.txt")
        self.ok("cmp end.txt logs.txt")
        for name in ("large", "output", "logs", "end"):
            self.ok(f"rm {name}.txt")

    @needs("has_redirection")
    @needs("has_test_options")
    def test_reader_gone(self):
        # The program is told that nobody reads its output, and exits
        self.assertEqual("y\n", self.ok(
            "yes | ocre run -n c cli cat | head -n 1"))
        self.assertEqual("100\n", self.ok("ocre wait c"))

    @needs("has_redirection")
    @needs("has_two_terminals")
    @needs("has_test_options")
    def test_kill_with_endless_output(self):
        second.start_command("yes | ocre run -n c cli cat > /dev/null")
        for _ in range(100):
            if first.run("ocre logs c | head -n 1")[0] == "y\n":
                break
            first.wait(0.1)
        else:
            self.fail("There is no output")
        self.ok("ocre kill c")
        self.assertEqual("137\n", self.ok("ocre wait c"))
        second.finish_command()

    @needs("has_redirection")
    def test_redirection(self):
        self.ok("ocre run -d -n c cli out one wait")
        self.ok("ocre ps > ps.txt")
        self.assertEqual(self.ok("ocre ps"), self.ok("cat ps.txt"))
        # The output of a container that is not detached
        self.ok("ocre run --rm cli out two > out.txt")
        self.assertEqual("two\n", self.ok("cat out.txt"))
        self.ok("rm ps.txt")
        self.ok("rm out.txt")

    @needs("has_redirection")
    def test_redirection_and_pipe(self):
        # The files are only for the first command
        self.ok("ocre run --rm cli out one > in.txt")
        self.assertEqual("two\none\n", self.ok(
            "ocre run --rm cli out two cat < in.txt | ocre run --rm cli cat"))
        self.assertEqual("three\n", self.ok(
            "ocre run --rm cli out two > out.txt | ocre run --rm cli out three"))
        self.assertEqual("two\n", self.ok("cat out.txt"))
        self.ok("rm in.txt")
        self.ok("rm out.txt")

    @needs("has_redirection")
    @needs("has_test_options")
    def test_detached_does_not_keep_the_pipe(self):
        # A detached container has no input, so the program before the pipe must not wait for somebody to read
        self.assertEqual("c\n", self.ok(
            "yes | ocre run -d -n c cli wait"))
        self.assertStatus("RUNNING", "c")

    @needs("has_two_terminals")
    @needs("has_separate_terminals")
    def test_terminal_does_not_read(self):
        # The terminal of the user can stop to take the output at any moment. Nobody else waits for it. The devices throw
        # the output away after 5 seconds. So the container can write all of it, but it does not end before "ocre kill".
        second.start_command("ocre run -n c cli repeat 500000 wait")
        first.wait(2)
        self.assertStatus("RUNNING", "c")
        self.ok("ocre run -d -n other cli out hello")
        self.assertEqual("0\n", self.ok("ocre wait other"))
        self.assertEqual("c\n", self.ok("ocre kill c"))
        self.assertEqual("137\n", self.ok("ocre wait c"))
        second.finish_command()
        # The same with the other way to end it
        second.start_command("ocre start c")
        first.wait(2)
        self.assertEqual("c\n", self.ok("ocre stop c"))
        self.assertEqual("143\n", self.ok("ocre wait c"))
        second.finish_command()

    @needs("has_redirection")
    @needs("has_test_options")
    def test_kill_with_blocked_output(self):
        if not target.has_two_terminals or 0 < target.remote_places < 3:
            # A board without a network, or one where only two clients can be connected. Nobody can see here when the
            # pipe is full, so it has a second for this.
            write = target.group(first, "yes | ocre run -n c cli cat")
            kill = target.group(
                first, "sleep 1", "ocre kill c", "ocre wait c")
            self.assertEqual("c\n137\n", first.run(f"{write} | {kill}")[0])
            return
        # Nobody reads it, but the pipe is open until the other container ends
        write = target.group(second, "yes | ocre run -n c cli cat")
        hold = target.group(
            second, "ocre run -d -n hold cli wait", "ocre wait hold")
        second.start_command(f"{write} | {hold}")
        for name in ("c", "hold"):
            self.wait_until_running(name)
        # Until the pipe is full
        first.wait(1)
        self.assertEqual("c\n", self.ok("ocre kill c"))
        self.assertEqual("137\n", self.ok("ocre wait c"))
        self.ok("ocre kill hold")
        self.assertEqual("hold\n137\n", second.finish_command()[0])

    @needs("has_redirection")
    @needs("has_two_terminals")
    def test_follow_until_removed(self):
        second.start_command(
            "ocre run --rm -n c cli out one line > /dev/null")
        self.wait_until_running()
        first.start_command("ocre logs -f c")
        first.expect("one\n")
        # The program ends after this line
        second.type("two\r")
        self.assertEqual(("two\n", True), first.finish_command())
        second.finish_command()
        self.assertEqual({}, self.containers())

    @needs("has_redirection")
    def test_input_of_each_start(self):
        # The container is the same, but the input is the one of the command that starts it
        self.ok("ocre create -n c cli cat")
        for text in ("one", "two"):
            self.ok(f"echo {text} > input.txt")
            self.assertEqual(f"{text}\n", self.ok(
                "ocre start c < input.txt"))
        self.ok("rm input.txt")
        self.assertEqual("three\n", self.ok("echo three | ocre start c"))

    def test_input_from_the_terminal(self):
        # The same container again gets a new input, and nothing of the last one
        first.start_command("ocre run -n c cli cat")
        for text in ("one", "two"):
            first.wait(0.5)
            first.type(f"{text}\r")
            # What the user types, and the answer
            first.expect(f"{text}\n" * (1 + target.has_echo))
            first.type("\x04")
            self.assertTrue(first.finish_command()[1])
            self.assertEqual(f"{text}\n", self.ok("ocre logs c"))
            if text == "one":
                first.start_command("ocre start c")
        self.ok("ocre version")

    def test_ctrl_c_while_it_reads(self):
        for command in ("ocre run -n c cli out ready cat", "ocre start c"):
            with self.subTest(command):
                first.start_command(command)
                first.expect("ready\n")
                first.type("one\r")
                first.expect("one\n" * (1 + target.has_echo))
                # The rest of the line is lost
                first.type("two")
                if target.has_echo:
                    first.expect("two")
                first.type(CTRL_C)
                self.assertFalse(first.finish_command()[1])
                self.assertEqual("137\n", self.ok("ocre wait c"))
                self.assertEqual("ready\none\n", self.ok("ocre logs c"))

    @needs("can_signal_processes")
    def test_shell_after_ctrl_c(self):
        # Until it has ended, the container can read the terminal. So the shell must not be back before this, or the
        # container takes the next command. Nobody ends it while its supervisor is stopped.
        self.ok("ocre create -n c cli out ready cat")
        for again in (False, True):
            with self.subTest(again=again):
                first.start_command("ocre start c")
                first.expect("ready\n")
                supervisors = target.supervisors()
                self.assertTrue(supervisors)
                target.send_signal(signal.SIGSTOP, supervisors)
                try:
                    first.type(CTRL_C)
                    first.wait(0.5)
                    # With TCP, the container never reads the terminal itself
                    back = first.prompt in first.screen
                    if back:
                        self.assertFalse(first.finish_command()[1])
                    elif again:
                        # The user does not want to wait
                        first.type(CTRL_C)
                        first.expect(first.prompt)
                finally:
                    target.send_signal(signal.SIGCONT, supervisors)
                if not back and not again:
                    self.assertFalse(first.finish_command()[1])
                # After the second Ctrl-C, the container can still read the first terminal
                self.assertEqual("137\n", self.ok(
                    "ocre wait c", terminal=second))
                self.assertEqual("ready\n", self.ok("ocre logs c"))


class Attach(TestCase):
    def attach(self, terminal, options=""):
        terminal.start_command(f"ocre attach {options} c")
        terminal.expect("Ctrl-C kills it.\n")
        # From now on, it gets each key
        terminal.wait(0.3)

    def assertLeft(self, terminal):
        output, success = terminal.finish_command()
        self.assertIn("Container 'c' is still running\n", output)
        self.assertTrue(success)
        self.assertStatus("RUNNING", "c", terminal)

    def test_input(self):
        self.ok("ocre run -d -i -n c cli cat")
        self.attach(first)
        # What the user sees while typing, where it is possible to correct it, and what the container gets and writes. If
        # the computer is busy, Linux can deliver the first one later.
        first.type("helo\x7flo\r")
        self.assertCountEqual(["helo\b \blo", "hello"], [
                              first.expect("\n"), first.expect("\n")])
        # Any other key after Ctrl-X is for the container
        first.type(CTRL_X + "x\r")
        first.expect("x\n")
        first.expect("x\n")
        first.type(CTRL_X)
        first.wait(0.3)
        first.type("d")
        self.assertLeft(first)
        self.assertEqual("hello\n\x18x\n", self.ok("ocre logs c"))

    def test_input_just_before_leaving(self):
        # Everything arrives at the same time
        self.ok("ocre run -d -i -n c cli cat")
        for text in ("one", "two"):
            self.attach(first)
            first.type(f"{text}\r{CTRL_X}d")
            self.assertLeft(first)
        self.wait_for_log("c", "one\ntwo\n")

    @needs("has_linux_devices")
    @needs("has_two_terminals")
    def test_long_input_from_the_terminal(self):
        # Much more than what waits in memory. The container needs some time for it, but nothing is lost.
        self.ok("ocre run -d -i -n c cli cat")
        first.start_command("ocre attach c > /dev/null")
        first.expect("Ctrl-C kills it.\n")
        first.wait(0.3)
        lines = [f"{i:063}\n" for i in range(5000)]
        first.paste("".join(lines).replace("\n", "\r"))
        log = os.path.join(target.directory, "log.txt")
        for _ in range(300):
            self.ok(f"ocre logs c > {log}", terminal=second)
            if os.path.getsize(log) >= 64 * len(lines):
                break
            first.wait(0.1)
        first.type(CTRL_X + "d")
        self.assertLeft(first)
        self.assertEqual("".join(lines), self.ok("ocre logs c"))

    # The terminal of the container is only on Linux
    @needs("has_linux_devices")
    @needs("has_two_terminals")
    def test_input_from_a_file(self):
        # What means something in a terminal arrives as it is, and so does a line that is too long for one
        special = bytes(range(256))
        data = b"one\n" + special + b"\r\n\x03\n\x04\n" + \
            b"0123456789" * 1000 + b"\nno end"
        source = os.path.join(target.directory, "input.bin")
        log = os.path.join(target.directory, "log.bin")
        pathlib.Path(source).write_bytes(data)
        self.ok("ocre run -d -i -n c cli cat")
        second.start_command(f"ocre attach c < {source} > /dev/null")
        for _ in range(100):
            self.ok(f"ocre logs c > {log}")
            if len(pathlib.Path(log).read_bytes()) >= len(data):
                break
            first.wait(0.1)
        self.assertEqual(data, pathlib.Path(log).read_bytes())
        self.ok("ocre kill c")
        second.finish_command()

    @needs("has_linux_devices")
    @needs("has_two_terminals")
    def test_input_that_nobody_reads(self):
        lines = b"x" * 63 + b"\n"
        source = os.path.join(target.directory, "input.bin")
        pathlib.Path(source).write_bytes(lines * 5000)
        self.ok("ocre run -d -i -n c cli tick")
        # The output is still there
        second.start_command(f"ocre attach c < {source}")
        for _ in range(5):
            second.expect("tick ")
        # And the keys work, also after somebody has pasted a long text
        self.ok("ocre pause c")
        self.attach(first)
        first.paste((lines * 3000).decode().replace("\n", "\r"))
        first.type(CTRL_X + "d")
        output, success = first.finish_command()
        self.assertIn("Container 'c' is still running\n", output)
        self.assertTrue(success)
        self.ok("ocre unpause c")
        for _ in range(5):
            second.expect("tick ")
        self.attach(first)
        first.paste((lines * 3000).decode().replace("\n", "\r"))
        first.type(CTRL_C)
        first.finish_command()
        self.assertEqual("137\n", self.ok("ocre wait c"))
        second.finish_command()

    def test_end_of_the_input(self):
        self.ok("ocre run -d -i -n c cli cat out end")
        self.attach(first)
        first.type("hello\r")
        first.expect("hello\n")
        first.expect("hello\n")
        # In a line, it only sends what is already there
        first.type("wor\x04")
        first.expect("worwor")
        # At the start of a line, it is the end, so the program continues
        first.type("\x04")
        first.expect("end\n")
        self.assertTrue(first.finish_command()[1])
        self.assertEqual("0\n", self.ok("ocre wait c"))
        self.assertEqual("hello\nworend\n", self.ok("ocre logs c"))

    def test_input_of_the_next_start(self):
        go = "-D /go=messages,topic=go"
        self.ok(f"ocre run -d -i -n c {go} cli await /go cat out end")
        self.wait_until_ready()
        self.attach(first)
        first.type("unread\r")
        first.expect("unread\n")
        first.type(CTRL_X + "d")
        self.assertLeft(first)
        self.ok("ocre kill c")
        self.assertEqual("137\n", self.ok("ocre wait c"))
        # What the container did not read is lost, and the end is only for one run
        for previous in ("unread", "end"):
            with self.subTest(previous):
                self.ok("ocre start c")
                self.wait_until_ready()
                self.ok(f"ocre run --rm {go} cli write /go go")
                self.attach(first)
                first.type("again\r")
                first.expect("again\n")
                first.expect("again\n")
                first.type("\x04")
                first.expect("end\n")
                self.assertTrue(first.finish_command()[1])
                self.assertEqual("ready\nagain\nend\n",
                                 self.ok("ocre logs c"))

    def test_input_after_a_restart(self):
        self.ok(
            "ocre run -d -i -n c --restart always cli out begin cat out end")
        self.attach(first)
        for _ in range(2):
            first.type("hello\r")
            first.expect("hello\n")
            first.expect("hello\n")
            first.type("\x04")
            first.expect("end\n")
            first.expect("begin\n")
        first.type(CTRL_C)
        self.assertTrue(first.finish_command()[1])

    @needs("has_two_terminals")
    def test_several(self):
        self.ok("ocre run -d -i -n c cli cat")
        self.attach(first)
        self.attach(second)
        second.wait(0.5)
        first.type("one\r")
        first.expect("one\n")
        first.expect("one\n")
        second.expect("one\n")
        second.type("two\r")
        first.expect("two\n")
        second.expect("two\n")
        second.wait(0.5)
        second.type(CTRL_X + "d")
        self.assertLeft(second)
        first.type(CTRL_C)
        self.assertTrue(first.finish_command()[1])
        self.assertEqual("137\n", self.ok("ocre wait c"))

    def test_after_pause(self):
        # The program waited for the input the whole time, and does not notice the pause
        self.ok("ocre run -d -i -n c cli out ready cat")
        self.wait_until_ready()
        self.ok("ocre pause c")
        first.wait(1.5)
        self.ok("ocre unpause c")
        self.attach(first)
        first.type("hello\r")
        first.expect("hello\n")
        first.expect("hello\n")
        first.type(CTRL_X + "d")
        self.assertLeft(first)
        self.assertEqual("ready\nhello\n", self.ok("ocre logs c"))

    def test_paused(self):
        # It gets the input as soon as it continues
        self.ok("ocre run -d -i -n c cli out ready cat")
        self.wait_until_ready()
        self.ok("ocre pause c")
        self.attach(first)
        first.type("hello\r")
        first.expect("hello\n")
        first.type(CTRL_X + "d")
        self.assertTrue(first.finish_command()[1])
        self.assertStatus("PAUSED", "c")
        self.assertEqual("ready\n", self.ok("ocre logs c"))
        self.ok("ocre unpause c")
        self.wait_for_log("c", "ready\nhello\n")
        # It can also be killed
        self.ok("ocre pause c")
        self.attach(first)
        first.type(CTRL_C)
        self.assertTrue(first.finish_command()[1])
        self.assertStatus("STOPPED", "c")
        self.fails(
            "ocre attach c", "Failed to attach to container: Container 'c' is not running")

    def test_other_keys(self):
        self.ok("ocre run -d -i -n c cli cat")
        self.attach(first, "--detach-keys ctrl-p,ctrl-q")
        first.type("\x10\x11")
        self.assertLeft(first)
        self.attach(first, "--detach-keys x,ctrl-y")
        first.type("x\x19")
        self.assertLeft(first)
        self.assertFalse(first.run("ocre attach --detach-keys nothing c")[1])

    def test_only_output(self):
        self.ok("ocre run -d -n c cli tick")
        self.attach(first)
        first.type("nothing\r")
        self.assertNotIn("nothing", first.expect("tick 010\n"))
        first.type(CTRL_X + "d")
        self.assertLeft(first)

    @needs("has_redirection")
    @needs("has_test_options")
    def test_reader_gone(self):
        # The same as if the user leaves. The container keeps running.
        self.ok("ocre run -d -n c cli tick")
        # It only notices this at the next line. Until then, it has the terminal, and NSH does not wait for that.
        self.assertRegex(
            self.ok("ocre attach c 2> attach.txt | head -n 1; sleep 1"), r"^tick \d+\n$")
        self.assertNotIn("Failed", self.ok("cat attach.txt; rm attach.txt"))
        self.assertStatus("RUNNING", "c")

    @needs("has_redirection")
    def test_error_stream(self):
        self.ok("ocre run -d -i -n c cli line err problem")
        output = self.ok("echo hello | ocre attach c 2> errors.txt")
        self.assertIn("hello\n", output)
        self.assertNotIn("problem", output)
        self.assertIn("problem\n", self.ok("cat errors.txt"))
        self.ok("rm errors.txt")

    @needs("has_redirection")
    @needs("has_two_terminals")
    def test_streams(self):
        self.ok("ocre run -d -i -n c cli cat err problem")
        second.start_command("ocre attach c 2> errors.txt")
        # What is typed before it is attached can get lost
        for _ in range(100):
            if "Ctrl-C kills it.\n" in first.run("cat errors.txt")[0]:
                break
            first.wait(0.1)
        second.type("hello\r")
        second.expect("hello\n")
        second.expect("hello\n")
        # The end of the input, so the program continues
        second.type("\x04")
        second.finish_command()
        self.assertIn("problem\n", self.ok("cat errors.txt; rm errors.txt"))

    # Where the logs are in RAM, they are smaller than what this needs
    @needs("has_engine_messages_in_log")
    def test_slow_reader(self):
        # After "ocre stop", it writes much more than what fits in the pipes, but nobody reads it yet
        self.ok("ocre run -d -n c cli "
                "on-stop continue out ready wait repeat 50000")
        self.wait_until_ready()
        with target.new_client(second):
            second.start_command(
                "ocre attach c | (while [ ! -e read ]; do sleep 0.1; done; cat) > slow.txt")
            second.expect("Ctrl-C kills it.\n")
        # It does not have to wait, so it ends by itself
        self.ok("ocre stop c")
        self.assertEqual("0\n", self.ok("ocre wait c"))
        self.ok("touch read")
        second.finish_command()
        size, slow = (int(self.ok(command)) for command in (
            "ocre logs c | wc -c", "wc -c < slow.txt; rm slow.txt read"))
        self.assertGreater(size, 600000)
        self.assertGreater(slow, 0)
        self.assertLess(slow, size // 2)

    @needs("has_redirection")
    @needs("has_test_options")
    def test_container_does_not_read(self):
        # It has an input, but more arrives than what fits before it. The user can still leave.
        self.ok("ocre run -d -i -n c cli line wait")
        first.start_command("yes | ocre attach c")
        # Before it is attached, Ctrl-C only ends the client, without a message. With a board, this can take seconds.
        first.expect("y\n")
        first.wait(1)
        first.type(CTRL_C)
        self.assertIn("Failed to attach to container: Interrupted by a signal\n",
                      first.finish_command()[0])
        # Its own status, so the shell has waited for it, and its messages are not in the output of the next command
        self.assertEqual(1, first.status)
        self.assertEqual({"c"}, set(self.containers()))

    @needs("has_redirection")
    def test_input_from_a_pipe(self):
        self.ok("ocre run -d -i -n c cli line")
        write = target.group(first, target.leave_command, "sleep 2")
        # These keys are not special, so this goes on until the container has read them
        output = self.ok(f"{write} | ocre attach c")
        self.assertIn("\x18d\n", output)
        self.assertNotIn("is still running", output)
        self.assertEqual("0\n", self.ok("ocre wait c"))

    @needs("has_two_terminals")
    def test_lost_connection(self):
        global second
        self.ok("ocre run -d -i -n c cli cat")
        self.attach(second)
        second.type("one\r")
        second.expect("one\n")
        second.expect("one\n")
        second = target.reopen_terminal(second)
        self.assertStatus("RUNNING", "c")
        self.attach(second)
        second.type("three\r")
        second.expect("three\n")
        second.type(CTRL_X + "d")
        self.assertLeft(second)

    @needs("has_kill_without_terminal")
    @needs("has_two_terminals")
    def test_lost_connection_of_run(self):
        global second
        for program in ("tick", "cat"):
            with self.subTest(program):
                second.start_command(f"ocre run -n c cli out ready {program}")
                second.expect("ready\n")
                # The shell of the lost connection needs the end of its command. Otherwise, nobody could connect
                # anymore. For a container that reads, this is not the end of its input.
                second = target.reopen_terminal(second)
                self.assertEqual("137\n", self.ok("ocre wait c"))
                self.assertStatus("STOPPED", "c", second)
                self.ok("ocre rm c")

    @needs("has_two_terminals")
    @needs("has_preemption")
    def test_busy(self):
        # Who is attached looks for keys again and again. This must not give a busy container all the time.
        self.ok("ocre run -d -n c cli out ready busy")
        self.wait_for_log("c", "ready\n")
        self.attach(second)
        for _ in range(3):
            self.assertStatus("RUNNING", "c")
        second.type("\x18d")
        self.assertLeft(second)

    @needs("has_two_terminals")
    def test_ends_with_the_container(self):
        self.ok("ocre run -d -n c cli tick")
        self.attach(second)
        second.expect("tick ")
        self.ok("ocre kill c")
        self.assertTrue(second.finish_command()[1])
        self.fails("ocre attach c", "is not running")


# What docs/using/cli and docs/using/vfs document, but not every target has, with the attribute of the target that
# tells it
NOT_EVERYWHERE = {
    "has_network": ["-D tcp_client", "-D tcp_client,dst=HOST", "-D tcp_client,port=PORT",
                    "-D tcp_server", "-D tcp_server,port=PORT",
                    "-D net", "-D net,connect", "-D net,listen", "-D net,listen=PORT", "-D net,udp"],
    "interface": ["-D tcp_client,interface=NAME", "-D tcp_server,interface=NAME", "-D net,interface=NAME"],
    "led": ["-D gpio", "-D gpio,name=NAME", "-D gpio,out"],
    "gpio_port": ["-D gpio,port=LABEL", "-D gpio,pin=N"],
    "has_gpio_inputs": ["-D gpio,low", "-D gpio,pull=up",
                        "-D gpio,edge=rising", "-D gpio,edge=falling", "-D gpio,edge=both"],
    "has_pull_down": ["-D gpio,pull=down"],
    "has_mmio": ["-D mmio", "-D mmio,addr=ADDRESS", "-D mmio,size=BYTES", "-D mmio,width=N", "-D mmio,ro"],
    "remote_key": ["ocre -K KEY_FILE"],
    "has_redirection": ["ocre login --password-stdin"],
}


def documented_commands():
    """What the page says for this target, without what is only for the others"""
    return Page(select((ROOT / "docs/using/cli/ocre.md").read_text(encoding="utf-8"), target.reader))


def compare_with_documentation():
    """What the tests used, and what is documented: the names that are not in both, for each kind of difference. If
    several processes have a part of the tests each, combine() puts them together."""
    page = documented_commands()
    drivers = Drivers(ROOT / "docs/using/vfs")
    documented = page.names() | drivers.names
    used = page.parse(f"ocre {target.options}")
    for command, success in Terminal.finished:
        if success:
            used |= page.parse(command) | drivers.parse(command)
    # The key is only in the page of a command that also has the option for the address
    not_everywhere = {name for attribute, names in NOT_EVERYWHERE.items()
                      if attribute != "remote_key" or target.has_socket_option
                      for name in names}
    missing = {name for attribute, names in NOT_EVERYWHERE.items()
               if not getattr(target, attribute) for name in names}
    return {"unused": sorted(documented - used - missing), "undocumented": sorted(used - documented),
            "unknown": sorted(not_everywhere - documented)}


DIFFERENCES = {
    "unused": "The documentation has this, but no test used it with success. Add a case to test_cli.py. If this target "
              "does not have it, say it in the page, or use an attribute in targets.py, and NOT_EVERYWHERE:",
    "undocumented": "The tests used this with success, but it is not in the documentation:",
    "unknown": "NOT_EVERYWHERE has this, but it is not in the documentation:",
}


def describe(differences):
    """As text for the user. Nothing if there are none."""
    return "\n".join("\n  ".join([DIFFERENCES[kind], *names]) for kind, names in differences.items() if names)


def combine(parts):
    """The differences of all the parts of the tests together. It is enough if one of them has used something."""
    return {
        "unused": sorted(set.intersection(*(set(part["unused"]) for part in parts))),
        "undocumented": sorted(set.union(*(set(part["undocumented"]) for part in parts))),
        "unknown": parts[0]["unknown"],
    }


def give_up(seconds):
    """Called in another thread when the test takes too long. The limit of a CI job would not tell where it hangs."""
    print(
        f"\nThe test did not finish in {seconds} seconds. It is here:", file=sys.stderr)
    faulthandler.dump_traceback()
    with contextlib.suppress(Exception):
        target.stop()
    os._exit(1)


class PartLoader(unittest.TestLoader):
    """Only takes one of several parts of the tests, always the same ones. The slow tests are often next to each other,
    so neighbours are in different parts."""

    def __init__(self, part, count):
        super().__init__()
        self.part = part
        self.count = count

    def select(self, suite):
        def flatten(tests):
            for test in tests:
                if isinstance(test, unittest.TestSuite):
                    yield from flatten(test)
                else:
                    yield test
        return self.suiteClass(list(flatten(suite))[self.part - 1::self.count])

    # Without names, Python calls the first one, and otherwise the second one
    def loadTestsFromModule(self, *args, **kwargs):
        return self.select(super().loadTestsFromModule(*args, **kwargs))

    def loadTestsFromNames(self, *args, **kwargs):
        return self.select(super().loadTestsFromNames(*args, **kwargs))


def run_parts(count, arguments):
    """Start this program once for each part of the tests, at the same time. Returns if all of them succeeded."""
    failed = []

    def see(part, line):
        # The name of a failed test comes again at the end, because its reason is between the lines of the others
        if line.startswith(("FAIL: ", "ERROR: ")):
            failed.append(f"{part}| {line}")

    results = []
    success = True
    with tempfile.TemporaryDirectory(prefix="ocre-cli-parts-") as directory:
        files = {part: pathlib.Path(directory, str(part))
                 for part in range(1, count + 1)}
        statuses = parallel.run({part: [sys.executable, __file__, "--part", f"{part}/{count}", "--result", file,
                                        *arguments] for part, file in files.items()}, sys.stderr, see)
        for part, file in files.items():
            status = statuses[part]
            result = json.loads(file.read_text()) if file.exists() else {
                "total": 0, "failures": 0, "skipped": 0, "differences": None}
            if status and not result["failures"]:
                # Something else than a test, for example a signal or the time limit
                failed.append(
                    f"Part {part}/{count} did not finish, or not as it should: its status is {status}\n")
                result["failures"] = 1
            success = success and status == 0
            results.append(result)
    total, failures, skipped = (sum(result[name] for result in results) for name in (
        "total", "failures", "skipped"))
    if not total:
        success = False
    if success and all(result["differences"] for result in results):
        total += 1
        differences = describe(
            combine([result["differences"] for result in results]))
        if differences:
            print(f"\n{differences}", file=sys.stderr)
            failures += 1
            success = False
    print("".join(failed), end="", file=sys.stderr, flush=True)
    return show_result(success, total, failures, skipped)


def show_result(success, total, failures, skipped):
    """The same summary as the other tests, which use Unity"""
    sys.stderr.flush()
    print("\n-----------------------")
    print(f"{total} Tests {failures} Failures {skipped} Ignored")
    print("OK" if success else "FAIL")
    return success


def read_jobs(text):
    """The value of --jobs or of OCRE_CLI_JOBS"""
    if not re.fullmatch("0*[1-9][0-9]*", text, re.ASCII):
        raise argparse.ArgumentTypeError(
            f"'{text}' is not a number of parts, such as 4")
    return int(text)


def read_part(text):
    """The value of --part, as two numbers"""
    match = re.fullmatch("([0-9]+)/([0-9]+)", text, re.ASCII)
    if not match or not 1 <= int(match[1]) <= int(match[2]):
        raise argparse.ArgumentTypeError(
            f"'{text}' is not one of several parts, such as 1/4")
    return int(match[1]), int(match[2])


def split_command_line():
    """The options for the parts, which are before the others. Returns them, and the others."""
    parser = argparse.ArgumentParser(add_help=False, allow_abbrev=False)
    # A default that is a text is read as if it was in the command line
    parser.add_argument("--jobs", type=read_jobs,
                        default=os.environ.get("OCRE_CLI_JOBS") or "1")
    parser.add_argument("--part", type=read_part)
    parser.add_argument("--result")
    return parser.parse_known_args()


def main():
    global target

    options, command_line = split_command_line()

    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="Before these arguments, --jobs N runs N parts of the tests at the same time, and --part K/N runs only one "
        "of them. The environment variable OCRE_CLI_JOBS is the same as --jobs.")
    programs = parser.add_subparsers(dest="target", required=True)

    daemonless = programs.add_parser("daemonless")
    daemonless.add_argument(
        "ocre", help="path of the command line without a daemon")

    daemon = programs.add_parser("daemon")
    daemon_tcp = programs.add_parser(
        "daemon-tcp", help="with a TCP address for all the commands")
    daemon_key = programs.add_parser(
        "daemon-key", help="the same, with a key")
    for arguments in (daemon, daemon_tcp, daemon_key):
        arguments.add_argument("ocre", help="path of the command line")
        arguments.add_argument("ocred", help="path of the daemon")

    oci = programs.add_parser("oci")
    oci.add_argument("ocre", help="path of the command line")
    oci.add_argument("image", help="name of the OCI image, such as ocre:test")

    firmware = programs.add_parser("firmware")
    firmware.add_argument("build_dir")

    nuttx = programs.add_parser("nuttx")
    nuttx.add_argument("board", choices=("sim", "qemu-armv7a"))
    nuttx.add_argument("build_dir")

    board = programs.add_parser("board", help="with the firmware for Zephyr")
    nuttx_board = programs.add_parser(
        "nuttx-board", help="with the firmware for NuttX")
    for arguments in (firmware, nuttx, board, nuttx_board):
        arguments.add_argument(
            "--remote", metavar="OCRE",
            help="path of the command line of this computer, to use it for all the commands, over the network")
    for arguments in (firmware, nuttx, board, nuttx_board):
        arguments.add_argument(
            "--published", action="store_true",
            help="the firmware is the one for the users, without the options of the tests")
    for arguments in (board, nuttx_board):
        arguments.add_argument(
            "serial", help="serial port with the console of the board, such as /dev/ttyACM0")
        arguments.add_argument(
            "--address", help="address of the board, if it has a network. The second terminal is a session of its SSH server.")
        arguments.add_argument(
            "--server", help="address of this computer, if the board has a network")
        arguments.add_argument(
            "--certificates", help="directory from build.sh, if the board has a network and https")
        arguments.add_argument(
            "--connect", metavar="FILE", type=argparse.FileType("r", encoding="utf-8"),
            help="file with the commands that connect the board to the network, one in each line. The tests that restart "
            "the board need it.")
        arguments.add_argument(
            "--clients", metavar="N", type=int, default=2,
            help="CONFIG_OCRE_REMOTE_MAX_CLIENTS of the firmware, for --remote")
        arguments.add_argument(
            "--rp2350-e9", action="store_true",
            help="the chip has this error, so a pin with pull=down can stay high, and the test does not use it")

    image = programs.add_parser("image")
    image.add_argument(
        "file", help="where to write the image for a board without a network")

    authorities = programs.add_parser("certificates")
    authorities.add_argument(
        "directory", help="where to create the authorities that the firmware has to trust")

    args, others = parser.parse_known_args(command_line)

    if args.target == "image":
        pathlib.Path(args.file).write_bytes(make_image("cli", read_app("cli")))
        return

    if args.target == "certificates":
        certificates.create_authorities(args.directory)
        return

    # A simulator uses the network of this computer. The firmware for the users always listens on the same port there.
    has_one_port = getattr(args, "published", False) and args.remote and (
        args.target == "nuttx" and args.board == "sim" or
        args.target == "firmware" and not targets.is_zephyr_in_qemu(args.build_dir))

    if has_one_port or args.target in ("oci", "board", "nuttx-board"):
        # There is only one board, one container with this name, or one port
        if options.part:
            parser.error(f"--part does not work with {args.target}")
    elif options.part:
        targets.Target.part = options.part[0]
    elif options.jobs > 1:
        sys.exit(0 if run_parts(options.jobs, command_line) else 1)

    if args.target == "daemonless":
        target = targets.Daemonless(args.ocre)
    elif args.target == "daemon":
        target = targets.Daemon(args.ocre, args.ocred)
    elif args.target == "daemon-tcp":
        target = targets.DaemonTcp(args.ocre, args.ocred)
    elif args.target == "daemon-key":
        target = targets.DaemonKey(args.ocre, args.ocred)
    elif args.target == "oci":
        target = targets.OciImage(args.ocre, args.image)
    elif args.target == "nuttx":
        nuttx = targets.NuttxRemote if args.remote else targets.Nuttx
        target = nuttx(args.board, args.build_dir, args.published,
                       *([args.remote] if args.remote else []))
    elif args.target in ("board", "nuttx-board") and (args.address is None) != (args.server is None):
        parser.error("--address and --server need each other")
    elif args.target in ("board", "nuttx-board") and args.certificates and not args.address:
        parser.error("--certificates needs --address")
    elif args.target in ("board", "nuttx-board") and args.connect and not args.address:
        parser.error("--connect needs --address")
    elif args.target in ("board", "nuttx-board") and args.remote and not args.connect:
        parser.error("--remote needs --address and --connect")
    elif args.target in ("board", "nuttx-board"):
        arguments = (args.serial, args.address, args.server, args.certificates,
                     args.connect and args.connect.read().splitlines(), args.published)
        nuttx = args.target == "nuttx-board"
        if args.remote:
            board = targets.NuttxBoardRemote if nuttx else targets.ZephyrBoardRemote
            target = board(*arguments, args.remote, args.clients)
        else:
            target = (targets.NuttxBoard if nuttx else targets.Board)(
                *arguments)
        if args.rp2350_e9:
            target.pulled_levels = {options: level for options, level in target.pulled_levels.items()
                                    if "pull=down" not in options}
    else:
        firmware = targets.ZephyrRemote if args.remote else targets.Firmware
        target = firmware(args.build_dir, args.published,
                          *([args.remote] if args.remote else []))

    differences = skips.compare(
        target.system, {name for name in needed if not getattr(target, name)}, getattr(args, "published", False))
    if differences:
        sys.exit("\n".join(differences))

    # A real board can need more than an hour, and the others less than 10 minutes
    limit = 7200 if args.target in ("board", "nuttx-board") else 1800
    seconds = int(os.environ.get("OCRE_CLI_TIMEOUT", limit))
    timer = threading.Timer(seconds, give_up, [seconds])
    timer.daemon = True
    if seconds:
        timer.start()

    loader = PartLoader(
        *options.part) if options.part else unittest.defaultTestLoader
    test = parallel.run_tests(others, testLoader=loader)
    timer.cancel()

    failures = len(test.result.failures) + len(test.result.errors)
    # With only a few tests, some parts have none
    success = test.result.wasSuccessful() and (
        test.result.testsRun > 0 or options.part)
    skipped = len(test.result.skipped)
    total = test.result.testsRun
    differences = None
    if success and not test.testNames and not test.testNamePatterns:
        # All the tests, and not only some of them
        differences = compare_with_documentation()
        if not options.part:
            total += 1
            text = describe(differences)
            if text:
                print(f"\n{text}", file=sys.stderr)
                failures += 1
                success = False
    if options.result:
        # It gets its name when it is complete
        part_of_result = pathlib.Path(f"{options.result}.new")
        part_of_result.write_text(json.dumps(
            {"total": total, "failures": failures, "skipped": skipped, "differences": differences}))
        part_of_result.replace(options.result)
    sys.exit(0 if show_result(success, total, failures, skipped) else 1)


if __name__ == "__main__":
    main()

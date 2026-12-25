#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Test the OCI image, in the way that its documentation says to use it.

Check docs/tests/PackageTests.md.
"""

import argparse
import functools
import http.server
import json
import pathlib
import re
import ssl
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import urllib.request

from test_packages import ENGINE, docker

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.append(str(ROOT / "tests/system/cli"))

from terminal import ProcessTerminal  # noqa: E402
from test_cli import read_app  # noqa: E402

# All the containers, volumes and images of the test start with this
PREFIX = "ocre-img-test"

IMAGES = "/var/lib/ocre/images"

# How long the daemon waits for the containers, and a bit more
STOP_TIMEOUT = "20"

image = None
directory = None


class Handler(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *arguments):
        pass


def start_server(tls=None):
    """A web server with the images. Returns its address for the containers."""
    server = http.server.ThreadingHTTPServer(
        ("0.0.0.0", 0), functools.partial(Handler, directory=directory))
    if tls:
        server.socket = tls.wrap_socket(server.socket, server_side=True)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return f"{'https' if tls else 'http'}://host.docker.internal:{server.server_address[1]}"


class ImageTest(unittest.TestCase):
    maxDiff = None

    def setUp(self):
        name = self._testMethodName.removeprefix("test_").replace("_", "-")
        self.name = f"{PREFIX}-{name}"
        self.addCleanup(docker, "volume", "rm", "-f", self.name, check=False)
        self.addCleanup(self.remove)
        self.remove()
        docker("volume", "rm", "-f", self.name)

    def remove(self):
        docker("rm", "-f", "-v", self.name, check=False)

    def run_image(self, *options, tag=None):
        """Start the daemon, and wait until it can be used"""
        docker("run", "-d", "--name", self.name, "--stop-timeout", STOP_TIMEOUT,
               "--add-host", "host.docker.internal:host-gateway", *options, tag or image)
        self.wait_until_ready()

    def wait_until_ready(self):
        # The daemon answers only after it has started the containers
        self.wait_for(lambda: not docker("exec", self.name, "ocre", "ps", check=False).returncode,
                      "The daemon does not answer")

    def wait_for(self, function, message, timeout=60):
        deadline = time.monotonic() + timeout
        while not function():
            if time.monotonic() > deadline:
                self.fail(
                    f"{message}\n{docker('logs', self.name, check=False).stdout}")
            time.sleep(0.2)

    def execute(self, *command):
        return docker("exec", self.name, *command).stdout

    def ocre(self, *arguments):
        return self.execute("ocre", *arguments)

    def copy_image(self, name="cli.wasm"):
        docker("cp", f"{directory}/{name}", f"{self.name}:{IMAGES}/")

    def start_container(self, name, *options, commands=("wait",)):
        """Start a container of Ocre, and wait until it runs"""
        self.ocre("run", "-d", "-n", name, *options,
                  "cli.wasm", "out", "ready", *commands)
        self.wait_for_runs(name, 1)

    def wait_for_runs(self, name, count):
        self.wait_for(lambda: self.ocre("logs", name).count("ready\n") == count,
                      f"'{name}' did not start {count} times")

    def statuses(self):
        lines = self.ocre("ps").splitlines()
        return {name: status.strip() for name, status, _ in (line.split("\t") for line in lines[1:])}

    def exit_code(self):
        return docker("inspect", "-f", "{{.State.ExitCode}}", self.name).stdout.strip()

    def test_contents(self):
        version = (ROOT / "src/common/version.h").read_text().split('"')[1]
        # This does not need the daemon
        output = docker("run", "--rm", "--name", self.name,
                        image, "ocre", "version").stdout
        self.assertIn(f"Ocre version: {version}\nMode: daemon\n", output)
        commit = re.search("^Commit ID: (.*)$", output, re.MULTILINE).group(1)
        self.assertRegex(commit, "^[0-9a-f]{40}(-dirty)?$")

        config = json.loads(docker("image", "inspect", image).stdout)[
            0]["Config"]
        labels = {name.removeprefix("org.opencontainers.image."): value
                  for name, value in config["Labels"].items()}
        self.assertEqual(version, labels["version"])
        self.assertEqual(commit, labels["revision"])
        self.assertRegex(labels["created"], r"^\d{4}-\d\d-\d\dT[\d:]{8}Z$")
        for name in ("title", "description", "url", "source", "documentation", "vendor", "licenses"):
            self.assertTrue(labels[name], name)
        self.assertEqual(["/var/lib/ocre"], list(config["Volumes"]))

        self.run_image()
        self.assertEqual("ocre\n", self.execute("id", "-un"))
        self.assertEqual("700 ocre\n", self.execute(
            "stat", "-c", "%a %U", "/var/lib/ocre"))
        self.assertEqual("600 ocre\n", self.execute(
            "stat", "-c", "%a %U", "/run/ocre/ocre.sock"))
        # No images, but the licenses are there
        self.assertEqual(1, len(self.ocre("images").splitlines()))
        self.execute("test", "-s", "/usr/share/doc/ocre-daemon/copyright")

    def test_first_steps(self):
        self.run_image()
        self.copy_image()
        self.assertEqual("hello\n", self.ocre(
            "run", "--rm", "cli.wasm", "out", "hello"))
        # The image that was copied can also be removed
        self.ocre("image", "rm", "cli.wasm")
        self.ocre("pull", f"{url}/cli.wasm")
        self.start_container("c", commands=["exit", "7"])
        self.assertEqual("7\n", self.ocre("wait", "c"))
        result = docker("exec", self.name, "ocre", "run",
                        "nothing.wasm", check=False)
        self.assertNotEqual(0, result.returncode)

    def test_processes(self):
        self.run_image()
        self.copy_image()
        self.start_container("running")
        for _ in range(5):
            self.ocre("run", "-d", "--rm", "cli.wasm")
        self.wait_for(lambda: list(self.statuses()) ==
                      ["running"], "There are still containers")
        # The daemon, and the two of the container. Nothing that has ended stays as a zombie.
        self.wait_for(lambda: self.execute("ps", "-o", "user,args").splitlines()[1:-1] == ["ocre     ocred"] * 3,
                      "There are other processes")

    def test_stop(self):
        self.run_image("-v", f"{self.name}:/var/lib/ocre")
        self.copy_image()
        self.start_container("clean", commands=[
                             "on-stop", "continue", "wait", "out", "goodbye", "exit", "3"])
        start = time.monotonic()
        docker("stop", self.name)
        self.assertLess(time.monotonic() - start, 8)
        self.assertEqual("0", self.exit_code())
        docker("start", self.name)
        self.wait_until_ready()
        self.assertEqual("3\n", self.ocre("wait", "clean"))
        self.assertEqual("ready\nstopping\ngoodbye\n",
                         self.ocre("logs", "clean"))

        # This one does not end by itself. The daemon kills it before Docker or Podman kills the daemon.
        self.start_container("slow", "--restart", "always",
                             commands=["on-stop", "ignore", "wait"])
        start = time.monotonic()
        docker("stop", self.name)
        self.assertGreater(time.monotonic() - start, 9)
        self.assertEqual("0", self.exit_code())
        docker("start", self.name)
        self.wait_for_runs("slow", 2)

        # The other way around. Nothing is lost.
        self.ocre("start", "clean")
        docker("stop", "-t", "1", self.name)
        self.assertEqual("137", self.exit_code())
        docker("start", self.name)
        self.wait_for_runs("slow", 3)
        self.assertEqual({"clean": "STOPPED", "slow": "RUNNING"},
                         self.statuses())
        self.assertEqual("3\n", self.ocre("wait", "clean"))

    def test_restart(self):
        options = ("-v", f"{self.name}:/var/lib/ocre")
        self.run_image(*options)
        self.copy_image()
        for policy in ("no", "always", "unless-stopped"):
            self.start_container(policy, "--restart", policy, "-v", "data:/data",
                                 commands=["write", "/data/a.txt", policy, "wait"])
        self.start_container("killed", "--restart", "unless-stopped")
        self.ocre("kill", "killed")

        def restart():
            docker("restart", self.name)

        def crash():
            docker("kill", self.name)
            docker("start", self.name)

        def replace():
            # As an update to a new image
            docker("stop", self.name)
            self.remove()
            self.run_image(*options)

        for runs, action in enumerate((restart, crash, replace), 2):
            with self.subTest(action.__name__):
                action()
                self.wait_until_ready()
                self.wait_for_runs("always", runs)
                self.wait_for_runs("unless-stopped", runs)
                self.assertEqual({"no": "STOPPED", "always": "RUNNING", "unless-stopped": "RUNNING",
                                  "killed": "STOPPED"}, self.statuses())
        self.assertEqual("NAME\ndata\n", self.ocre("volume", "ls"))

    def test_volume_in_use(self):
        options = ("-v", f"{self.name}:/var/lib/ocre")
        self.run_image(*options)
        result = docker("run", "--rm", "--name",
                        f"{self.name}-other", *options, image, check=False)
        self.assertEqual(1, result.returncode)
        self.assertIn(
            "'/var/lib/ocre': it is in use by a daemon", result.stdout)
        self.ocre("ps")

    def test_network(self):
        self.run_image("-p", "127.0.0.1::8080")
        self.copy_image("server.wasm")
        port = docker("port", self.name, "8080").stdout.strip()
        self.ocre("run", "-d", "-n", "web", "-k",
                  "networking", "server.wasm")

        def answers():
            try:
                with urllib.request.urlopen(f"http://{port}/", timeout=5) as response:
                    return response.read() == b"hello\n"
            except OSError:
                return False
        self.wait_for(answers, "The container does not answer")
        # Only while it runs
        self.ocre("stop", "web")
        self.assertFalse(answers())

    def test_https(self):
        with tempfile.TemporaryDirectory() as certificates:
            certificate = f"{certificates}/cert.pem"
            key = f"{certificates}/key.pem"
            subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "2",
                            "-subj", "/CN=host.docker.internal", "-addext",
                            "subjectAltName=DNS:host.docker.internal", "-keyout", key, "-out", certificate],
                           check=True, capture_output=True)
            tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            tls.load_cert_chain(certificate, key)
            address = f"{start_server(tls)}/cli.wasm"

            self.run_image()
            result = docker("exec", self.name, "ocre",
                            "pull", address, check=False)
            self.assertNotEqual(0, result.returncode)
            self.assertIn("certificate", result.stdout)
            self.assertNotIn("cli.wasm\t", self.ocre("images"))
            # The ones of the public authorities are there
            count = self.execute(
                "grep", "-c", "BEGIN CERTIFICATE", "/etc/ssl/certs/ca-certificates.crt")
            self.assertGreater(int(count), 50)

            self.remove()
            self.run_image(
                "-v", f"{certificate}:/etc/ssl/certs/ca-certificates.crt:ro,z")
            self.ocre("pull", address)
            self.assertEqual("hello\n", self.ocre(
                "run", "--rm", "cli.wasm", "out", "hello"))

    def test_other_user(self):
        # A directory of another user, as with a bind mount. This does not depend on the computer.
        result = docker("run", "--rm", "--name", self.name, "--tmpfs", "/var/lib/ocre:mode=755",
                        image, check=False)
        self.assertEqual(1, result.returncode)
        self.assertIn(
            "Failed to use working directory '/var/lib/ocre': Permission denied\n", result.stdout)
        # Then use this user. Nothing else has to be written.
        volume = ("-v", f"{self.name}:/var/lib/ocre")
        docker("run", "--rm", "--name", self.name, "--user", "root", *volume, image,
               "chown", "-R", "1234:1234", "/var/lib/ocre")
        self.run_image("--user", "1234:1234", *volume, "--read-only", "--tmpfs", "/run/ocre", "--cap-drop", "ALL",
                       "--security-opt", "no-new-privileges")
        self.ocre("pull", f"{url}/cli.wasm")
        self.assertEqual("hello\n", self.ocre(
            "run", "--rm", "-k", "filesystem", "cli.wasm", "write", "/a.txt", "hello", "read", "/a.txt"))

    def test_own_image(self):
        """An image with the images of Ocre that the user wants"""
        self.addCleanup(docker, "image", "rm", self.name, check=False)
        # This is done before it, because the image is in use until then
        self.addCleanup(self.remove)
        with tempfile.TemporaryDirectory() as context:
            pathlib.Path(context, "Dockerfile").write_text(
                f"FROM {image}\nCOPY hello.wasm {IMAGES}/\n")
            pathlib.Path(context, "hello.wasm").write_bytes(read_app("cli"))
            # It can be the one of another processor
            platform = docker("image", "inspect", "-f",
                              "{{.Os}}/{{.Architecture}}", image).stdout.strip()
            docker("build", "--platform", platform, "-t", self.name, context)
        self.run_image("-v", f"{self.name}:/var/lib/ocre", tag=self.name)
        self.assertEqual("hello\n", self.ocre(
            "run", "--rm", "hello.wasm", "out", "hello"))
        self.ocre("pull", f"{url}/cli.wasm")

    def test_attach(self):
        self.run_image()
        self.copy_image()
        self.ocre("run", "-d", "-i", "-n", "c", "cli.wasm", "cat")
        terminal = ProcessTerminal(
            [ENGINE, "exec", "-it", self.name, "ocre", "attach", "c"])
        self.addCleanup(terminal.close)
        terminal.expect("Ctrl-C kills it.\n")
        terminal.wait(0.5)
        terminal.type("hello\r")
        terminal.expect("hello\n")
        terminal.expect("hello\n")
        terminal.type("\x18d")
        terminal.expect("Container 'c' is still running\n")
        self.assertEqual(0, terminal.process.wait(20))
        self.assertEqual({"c": "RUNNING"}, self.statuses())

    def test_command_line(self):
        """The same test as for the other programs, with the libraries and the user of the image"""
        test = "python3 -B /ocre/tests/system/cli/test_cli.py daemon /usr/bin/ocre /usr/bin/ocred"
        command = "apk add --no-cache python3 && exec su -s /bin/sh ocre -c"
        result = docker("run", "--rm", "--name", self.name, "--user", "root", "-v", f"{ROOT}:/ocre:ro,z",
                        image, "sh", "-c", f"{command} '{test}'", check=False)
        self.assertEqual(0, result.returncode, result.stdout)
        # Docker and Podman can mix the order of the two output streams
        summary = re.search("^[0-9]+ Tests .*$", result.stdout, re.MULTILINE)
        print(summary.group(0), end=" ", flush=True)


def main():
    global image, directory, url

    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("image", help="tag of the image, such as ocre:test")
    args, others = parser.parse_known_args()
    image = args.image

    with tempfile.TemporaryDirectory() as directory:
        for name in ("cli", "server"):
            path = pathlib.Path(directory, f"{name}.wasm")
            path.write_bytes(read_app(name))
            # "docker cp" keeps the permissions
            path.chmod(0o644)
        url = start_server()
        test = unittest.main(argv=[sys.argv[0], *others],
                             verbosity=2, exit=False)
    sys.exit(0 if test.result.wasSuccessful()
             and test.result.testsRun > 0 else 1)


if __name__ == "__main__":
    main()

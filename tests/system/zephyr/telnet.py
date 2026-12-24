#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Test the firmware with a real telnet connection, on native_sim.

Build it first, with the network of the computer (NSOS) and with telnet.conf.
Check docs/tests/SystemTests.md.
"""

import argparse
import os
import pty
import re
import signal
import socket
import subprocess
import sys
import threading
import time

PORT = 2323
START_TIMEOUT_S = 90  # It can still have to build something
TIMEOUT_S = 20

IAC, DO, ECHO, SUPPRESS_GO_AHEAD = 255, 253, 1, 3
NEGOTIATION = re.compile(rb"\xff[\xfb-\xfe].", re.DOTALL)
COLOR = re.compile(rb"\x1b\[[0-9;]*[A-Za-z]")


class Telnet:
    def __init__(self):
        deadline = time.monotonic() + START_TIMEOUT_S
        while True:
            try:
                self.socket = socket.create_connection(("127.0.0.1", PORT))
                break
            except ConnectionRefusedError:
                if time.monotonic() > deadline:
                    raise
                time.sleep(0.2)
        self.screen = b""
        self.type(bytes([IAC, DO, ECHO, IAC, DO, SUPPRESS_GO_AHEAD]))

    def type(self, keys):
        self.socket.sendall(keys)

    def expect(self, text):
        """Wait until this appears, and forget everything until there"""
        deadline = time.monotonic() + TIMEOUT_S
        while text not in self.clean():
            self.socket.settimeout(max(deadline - time.monotonic(), 0.01))
            try:
                data = self.socket.recv(4096)
            except socket.timeout:
                data = b""
            if not data:
                raise AssertionError(
                    f"Expected {text!r}, but got {self.clean()!r}")
            self.screen += data
        self.screen = self.clean().split(text, 1)[1]

    def clean(self):
        return COLOR.sub(b"", NEGOTIATION.sub(b"", self.screen))

    def run(self, command, expected):
        # Like the Enter key of a telnet client
        self.type(command + b"\r\0")
        self.expect(expected)
        self.expect(b"$ ")

    def close(self):
        self.socket.close()


def test(console):
    user = Telnet()
    user.type(b"\r\0")
    user.expect(b"$ ")

    # The answer has to be here, and not in the console
    user.run(b"ocre image ls", b"cat.wasm")
    user.run(b"ocre run -d -i -n id cat.wasm", b"id\r\n")
    assert b"SHA-256" not in b"".join(console)

    # Each key arrives immediately, so it is possible to leave
    user.type(b"ocre attach id\r\0")
    user.expect(b"kills it.")
    user.type(b"hello\r\0")
    user.expect(b"hello\r\nhello\r\n")
    user.type(b"\x18")
    time.sleep(0.2)
    user.type(b"d")
    user.expect(b"still running")
    user.expect(b"$ ")
    user.run(b"ocre logs id", b"hello\r\n")

    # The connection is lost. The next one can go on.
    user.type(b"ocre attach id\r\0")
    user.expect(b"kills it.")
    user.close()
    time.sleep(1)
    user = Telnet()
    user.type(b"again\r\0")
    user.expect(b"again\r\nagain\r\n")

    user.type(b"\x03")
    user.expect(b"$ ")
    user.run(b"ocre wait id", b"137\r\n")
    user.close()


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("build_dir", nargs="?", default="build")
    args = parser.parse_args()

    parent, child = pty.openpty()
    process = subprocess.Popen(
        ["west", "build", "-d", args.build_dir, "-t", "run"],
        stdin=child,
        stdout=child,
        stderr=child,
        start_new_session=True,
    )
    os.close(child)

    console = []

    def read_console():
        while True:
            try:
                data = os.read(parent, 4096)
            except OSError:  # Nobody has the other end of the terminal open
                return
            console.append(data)

    threading.Thread(target=read_console, daemon=True).start()

    try:
        test(console)
        error = None
    except (AssertionError, OSError) as e:
        error = e
    finally:
        os.killpg(process.pid, signal.SIGKILL)
        process.wait()

    if error:
        sys.stdout.buffer.write(b"".join(console))
        print(f"\nERROR: {error}")
        return 1

    print("OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())

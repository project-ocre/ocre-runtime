#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Run a system test that was already built, on native_sim or QEMU.

Zephyr does not exit when the tests finish. So, stop it when they print the
result. The exit status is zero only if all the tests passed.

It can also run the tests of another system, with the --command option.
"""

import argparse
import os
import pty
import re
import shlex
import signal
import subprocess
import sys
import threading

COLOR = re.compile(rb"\x1b\[[0-9;]*m")
RESULT = re.compile(rb"^(\d+) Tests (\d+) Failures (\d+) Ignored")


def stop(process, sig):
    try:
        os.killpg(process.pid, sig)
    except ProcessLookupError:
        pass


def read_lines(fd):
    buffer = b""
    while True:
        try:
            data = os.read(fd, 4096)
        except OSError:  # Nobody has the other end of the terminal open
            data = b""
        if not data:
            return
        sys.stdout.buffer.write(data)
        sys.stdout.buffer.flush()
        *lines, buffer = (buffer + data).split(b"\n")
        yield from lines


def main():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("build_dir", nargs="?", default="build")
    parser.add_argument("-t", "--timeout", type=float,
                        default=180, help="in seconds (default: %(default)s)")
    parser.add_argument("-c", "--command", type=shlex.split,
                        help="run this instead of the west build directory")
    args = parser.parse_args()

    # With a terminal, the simulator prints each line immediately
    parent, child = pty.openpty()
    process = subprocess.Popen(
        args.command or ["west", "build", "-d", args.build_dir, "-t", "run"],
        stdin=subprocess.DEVNULL,
        stdout=child,
        stderr=child,
        start_new_session=True,
    )
    os.close(child)

    timer = threading.Timer(args.timeout, stop, (process, signal.SIGKILL))
    timer.start()

    result = None
    try:
        for line in read_lines(parent):
            result = RESULT.match(COLOR.sub(b"", line))
            if result:
                break
        timed_out = not timer.is_alive()
    finally:
        timer.cancel()
        stop(process, signal.SIGTERM)
        try:
            process.wait(5)
        except subprocess.TimeoutExpired:
            pass
        stop(process, signal.SIGKILL)
        process.wait()

    if not result:
        if timed_out:
            print(f"\nERROR: no result after {args.timeout:g} seconds")
        else:
            print("\nERROR: the tests stopped before the end")
        return 1

    total, failures = int(result[1]), int(result[2])
    status = "OK" if total and not failures else "ERROR"
    print(f"\n{status}: {total} tests, {failures} failures")
    return 0 if status == "OK" else 1


if __name__ == "__main__":
    sys.exit(main())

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

# Unity prints the file of each test: "tests/system/context.c:123:test_name:PASS"
TEST = rb"%s:\d+:\w+:(PASS|FAIL|IGNORE)"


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
                        default=600, help="in seconds (default: %(default)s)")
    parser.add_argument("-c", "--command", type=shlex.split,
                        help="run this instead of the west build directory")
    parser.add_argument("-s", "--source",
                        help="fail if no test is from this file, such as context.c: "
                        "the program could be the one of another suite")
    parser.add_argument("-e", "--ends", action="store_true",
                        help="the program ends by itself after the result, so wait for this")
    args = parser.parse_args()

    # The simulator directly, because west would end before it. Then there is no time to write the data of the coverage.
    simulator = os.path.abspath(os.path.join(
        args.build_dir, "zephyr", "zephyr.exe"))
    command = ["west", "build", "-d", args.build_dir, "-t", "run"]
    directory = None
    if args.command:
        command = args.command
    elif os.path.exists(simulator):
        # The flash is a file in the current directory
        command = [simulator]
        directory = args.build_dir

    test = args.source and re.compile(
        rb"(^|[^\w.-])" + TEST % re.escape(args.source.encode()))
    found = not test

    # With a terminal, the simulator prints each line immediately
    parent, child = pty.openpty()
    process = subprocess.Popen(
        command,
        cwd=directory,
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
            line = COLOR.sub(b"", line)
            found = found or bool(test.search(line))
            result = RESULT.match(line)
            if result:
                break
        timed_out = not timer.is_alive()
    finally:
        timer.cancel()
        if result and args.ends:
            try:
                process.wait(10)
            except subprocess.TimeoutExpired:
                print("\nThe program did not end")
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
    if not found:
        print(f"\nERROR: no test of {args.source} has run")
        return 1

    status = "OK" if total and not failures else "ERROR"
    print(f"\n{status}: {total} tests, {failures} failures")
    return 0 if status == "OK" else 1


if __name__ == "__main__":
    sys.exit(main())

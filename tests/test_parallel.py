#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Tests of parallel.py: whatever ends the tests, they still remove what they have started"""

import os
import pathlib
import signal
import subprocess
import sys
import tempfile
import textwrap
import threading
import unittest

DIRECTORY = pathlib.Path(__file__).resolve().parent

# It says where it is, and then waits until a signal comes
TESTS = """
import signal, subprocess, sys, time, unittest
sys.path.insert(0, {directory!r})
import parallel

place, *arguments = sys.argv[1:]

def say(text):
    print(text, flush=True)

def wait(where):
    if where == place:
        say("ready")
        time.sleep(60)

def clean_module():
    say("module cleaned")

def setUpModule():
    unittest.addModuleCleanup(clean_module)
    wait("module")

class Tests(unittest.TestCase):
    def clean(self):
        if place != "failure":
            wait_for_signal()
        # A program that it starts can still be ended
        child = subprocess.Popen([sys.executable, "-c", "import time; print(1, flush=True); time.sleep(60)"],
                                 stdout=subprocess.PIPE)
        child.stdout.read(1)
        child.terminate()
        say(f"cleaned {{child.wait()}}")

    def test_1(self):
        self.addCleanup(self.clean)
        for i in range(3):
            with self.subTest(i):
                with self.subTest("inner"):
                    say(f"subtest {{i}}")
                    wait("subtest")
        wait("test")
        say("end of the test")
        self.assertNotEqual("failure", place)

    def test_2(self):
        say("next test")

def wait_for_signal():
    say("cleaning")
    # Another signal comes here
    sys.stdin.readline()

test = parallel.run_tests(arguments)
sys.exit(0 if test.result.wasSuccessful() else 1)
"""

# Two programs that wait, and say when they are ready and when they end. They only end when there is the file "go".
PROGRAMS = """
import sys
sys.path.insert(0, {directory!r})
import parallel

CHILD = '''
import os, pathlib, signal, sys, time
directory = pathlib.Path(sys.argv[1])
def end(*_):
    # The signal can come while print() still runs
    os.write(1, b"ending\\\\n")
    while not (directory / "go").exists():
        time.sleep(0.01)
    os.write(1, b"much text" * 100000 + b"\\\\nend\\\\n")
    (directory / sys.argv[2]).touch()
    sys.exit(3)
signal.signal(signal.SIGTERM, end)
print("ready", flush=True)
time.sleep(60)
'''

ready = set()

def see(name, line):
    ready.add(name)
    if sys.argv[1] == "see" and len(ready) == 2:
        raise ValueError("see() failed")

parallel.run({{name: [sys.executable, "-c", CHILD, sys.argv[2], name] for name in "ab"}}, sys.stdout, see)
"""


class Parallel(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.directory = pathlib.Path(directory.name)

    def start(self, program, *arguments, interrupt=signal.default_int_handler):
        def set_up():
            # If these tests run in the background, SIGINT is ignored
            signal.signal(signal.SIGINT, interrupt)

        file = self.directory / "program.py"
        file.write_text(textwrap.dedent(
            program.format(directory=str(DIRECTORY))))
        process = subprocess.Popen([sys.executable, file, *arguments], text=True, stdin=subprocess.PIPE,
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE, preexec_fn=set_up)
        # So a test that waits for the wrong thing fails
        timer = threading.Timer(20, process.kill)
        timer.start()
        self.addCleanup(process.communicate)
        self.addCleanup(process.kill)
        self.addCleanup(timer.cancel)
        return process

    def read_until(self, process, text):
        lines = []
        while text not in lines:
            line = process.stdout.readline()
            self.assertTrue(line, lines)
            lines.append(line.strip())
        return lines

    def interrupt(self, place, number):
        """Returns what the tests write after the signal"""
        process = self.start(TESTS, place)
        self.read_until(process, "ready")
        process.send_signal(number)
        if place != "module":
            self.read_until(process, "cleaning")
            for other in (signal.SIGINT, signal.SIGTERM):
                process.send_signal(other)
        output, error = process.communicate("\n", timeout=30)
        self.assertEqual(1, process.returncode, error)
        self.assertIn(signal.Signals(number).name, error)
        return output.splitlines()

    def test_signal_in_a_subtest(self):
        for number in (signal.SIGINT, signal.SIGTERM):
            with self.subTest(number):
                self.assertEqual(
                    [f"cleaned -{signal.SIGTERM.value}", "module cleaned"], self.interrupt("subtest", number))

    def test_signal_in_a_test(self):
        for number in (signal.SIGINT, signal.SIGTERM):
            with self.subTest(number):
                self.assertEqual(
                    [f"cleaned -{signal.SIGTERM.value}", "module cleaned"], self.interrupt("test", number))

    def test_signal_before_the_tests(self):
        for number in (signal.SIGINT, signal.SIGTERM):
            with self.subTest(number):
                self.assertEqual(["module cleaned"],
                                 self.interrupt("module", number))

    def test_ignored_signal(self):
        process = self.start(
            TESTS, "test", interrupt=signal.SIG_IGN)
        self.read_until(process, "ready")
        process.send_signal(signal.SIGINT)
        process.send_signal(signal.SIGTERM)
        error = process.communicate("\n", timeout=30)[1]
        self.assertIn("SIGTERM", error)
        self.assertNotIn("SIGINT", error)

    def test_options(self):
        for options, has_next in ([], True), (["-f"], False):
            with self.subTest(options):
                output, _ = self.start(
                    TESTS, "failure", *options).communicate(timeout=30)
                self.assertEqual(has_next, "next test" in output)
                self.assertIn("module cleaned", output)

    def start_programs(self, place, **options):
        return self.start(PROGRAMS, place, str(self.directory), **options)

    def read_until_all(self, process, texts):
        missing = {f"{name}| {text}" for name in "ab" for text in texts}
        while missing:
            line = process.stdout.readline()
            self.assertTrue(line, missing)
            missing.discard(line.strip())

    def check_programs(self):
        self.assertEqual({"program.py", "go", "a", "b"},
                         set(os.listdir(self.directory)))

    def test_signal_ends_the_programs(self):
        """Also if another signal comes while they still end. All of their output is there."""
        for number in (signal.SIGINT, signal.SIGTERM):
            with self.subTest(number):
                process = self.start_programs("")
                self.read_until_all(process, ["ready"])
                process.send_signal(number)
                self.read_until_all(process, ["ending"])
                for other in (signal.SIGINT, signal.SIGTERM):
                    process.send_signal(other)
                # It would end now if it did not wait for them
                with self.assertRaises(subprocess.TimeoutExpired):
                    process.wait(0.5)
                (self.directory / "go").touch()
                self.read_until_all(process, ["end"])
                self.assertEqual(128 + number, process.wait(30))
                self.check_programs()
                for name in ("go", "a", "b"):
                    (self.directory / name).unlink()

    def test_ignored_signal_with_programs(self):
        process = self.start_programs("", interrupt=signal.SIG_IGN)
        self.read_until_all(process, ["ready"])
        process.send_signal(signal.SIGINT)
        process.send_signal(signal.SIGTERM)
        (self.directory / "go").touch()
        process.communicate(timeout=30)
        self.assertEqual(128 + signal.SIGTERM, process.returncode)
        self.check_programs()

    def test_failure_ends_the_programs(self):
        """Also if they still write, and nobody needs it"""
        (self.directory / "go").touch()
        process = self.start_programs("see")
        _, error = process.communicate(timeout=30)
        self.assertEqual(1, process.returncode)
        self.assertIn("see() failed", error)
        self.check_programs()


if __name__ == "__main__":
    unittest.main()

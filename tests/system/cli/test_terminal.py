#!/usr/bin/env python3
# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Tests of terminal.py, with a shell that decides itself when it answers"""

import sys
import time
import unittest

from terminal import Ended, LinuxTerminal, NuttxShell, ProcessTerminal, ZephyrShell

# It reads each line, and answers to some of them late. The time is longer than every fixed one in terminal.py. Keys that
# are typed in between wait, as for a real shell.
SHELL = """
import sys, termios, time, tty

kind, prompt, late, extra = sys.argv[1:]
tty.setraw(0)

def say(text):
    sys.stdout.write(text)
    sys.stdout.flush()

def read_line():
    line = ""
    while (key := sys.stdin.read(1)) != "\\r":
        if not key:
            sys.exit()
        line += key
    return line

def answer(line):
    if line in ("retval", "echo $?"):
        return f"{status}\\n"
    if line in ("", "shell echo off", "cd /tmp"):
        return ""
    if line == "right":
        return "the answer\\n"
    if line == "fails":
        return "an error\\n"
    return f"{'nsh: ' if kind == 'nuttx' else ''}{line}: command not found\\n"

status = 0
say("Booting\\n" + prompt)
while True:
    line = read_line()
    if kind == "nuttx":
        say(line + "\\n")
    if late and line == late:
        time.sleep(1.5)
        # Only the first time
        late = ""
        say(extra)
    text = answer(line)
    if line not in ("retval", "echo $?"):
        status = 1 if line == "fails" else 0
    say(text + prompt)
"""


class ZephyrTerminal(ZephyrShell, ProcessTerminal):
    prompt = "ocre:~$ "


class NuttxTerminal(NuttxShell, ProcessTerminal):
    pass


class LateShellTest(unittest.TestCase):
    def open(self, kind, late="", extra=""):
        cls = {"zephyr": ZephyrTerminal, "nuttx": NuttxTerminal}[kind]
        command = [sys.executable, "-u", "-c", SHELL]
        terminal = cls([*command, kind, cls.prompt, late, extra], raw=True)
        self.addCleanup(terminal.close)
        return terminal

    def check(self, terminal):
        """Each command has its own answer, and not the one of another command"""
        for _ in range(2):
            self.assertEqual(("the answer\n", True), terminal.run("right"))
            self.assertEqual(("an error\n", False), terminal.run("fails"))

    def test_setup(self):
        for kind, commands in (("zephyr", ("", "shell echo off")), ("nuttx", ("", "cd /tmp"))):
            for late in commands:
                with self.subTest(kind=kind, late=late):
                    terminal = self.open(kind, late or "mark-1")
                    terminal.setup()
                    self.check(terminal)

    def test_synchronize(self):
        for kind in ("zephyr", "nuttx"):
            with self.subTest(kind=kind):
                terminal = self.open(kind, "slow")
                terminal.setup()
                # Nobody has read the answer to this one
                terminal.type("slow\r")
                terminal.synchronize()
                self.check(terminal)

    def test_message_in_the_background(self):
        # It has several lines, and for the shell of Zephyr, each part of it ends with a prompt
        message = "000] <inf> ocre: one\ntwo\nocre:~$ three\nocre:~$ "
        terminal = self.open("zephyr", "slow", message)
        terminal.setup()
        terminal.read_in_background()
        terminal.type("slow\r")
        self.check(terminal)

    def test_wait_for_message(self):
        terminal = self.open("zephyr", "slow", "It listens on port 1234\n")
        terminal.setup()
        terminal.type("slow\r")
        pattern = rb"port (\d+)\r?\n"
        # The second time, it was already there before
        for _ in range(2):
            self.assertEqual([b"1234"], terminal.wait_for_message(pattern))
        terminal.forget()
        self.check(terminal)
        with self.assertRaises(AssertionError):
            terminal.wait_for_message(pattern, 2, timeout=0.1)

    def test_output_before_the_end(self):
        """Nothing is lost of what the program wrote last, also if nobody has read it"""
        terminal = ProcessTerminal([sys.executable, "-c", "import time; print('the reason', flush=True); time.sleep(60)"],
                                   raw=True)
        terminal.read_in_background()
        deadline = time.monotonic() + 20
        while terminal.output.empty():
            self.assertLess(time.monotonic(), deadline)
            time.sleep(0.01)
        terminal.close()
        self.assertTrue(terminal.screen.endswith(
            "the reason\n"), terminal.raw)

    def test_shell_does_not_answer(self):
        terminal = self.open("zephyr")
        terminal.expect(terminal.prompt)
        terminal.process.kill()
        with self.assertRaises(Ended):
            terminal.setup()

    def test_linux(self):
        terminal = LinuxTerminal("true", None)
        self.addCleanup(terminal.close)
        # The sleep is longer than the fixed times in terminal.py
        terminal.type("sleep 1.5\r")
        terminal.synchronize()
        self.assertEqual(("hello\n", True), terminal.run("echo hello"))
        terminal.type("stty echo\n")
        terminal.synchronize()
        terminal.type("stty -echo\n")
        terminal.synchronize()
        self.assertEqual(("", False), terminal.run("false"))


if __name__ == "__main__":
    unittest.main()

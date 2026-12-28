# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

"""Terminals where the test types commands, like a person."""

import contextlib
import fcntl
import os
import pty
import re
import select
import signal
import socket
import subprocess
import termios
import time
import tty

TIMEOUT_S = 20

COLOR = re.compile(rb"\x1b\[[0-9;?]*[A-Za-z]")
TELNET_COMMAND = re.compile(rb"\xff[\xfb-\xfe].", re.DOTALL)


class Ended(AssertionError):
    """There is nothing at the other end anymore"""


class Terminal:
    """The command line. Everything is text, and the lines end with \\n."""

    # What the shell prints when it waits for a command
    prompt = None

    # Command of the shell that prints the status of the last one, and nothing else
    status_command = None

    # The commands that ended, in all the terminals, and if they succeeded
    finished = []

    def __init__(self):
        self.raw = b""
        self.start = 0
        # With a new connection, it is possible that this is not known
        self.command = ""
        self.status = None

    def read(self, timeout):
        """Returns the next bytes, or nothing if there are none in this time"""
        raise NotImplementedError

    def write(self, data):
        raise NotImplementedError

    def close(self):
        raise NotImplementedError

    @property
    def screen(self):
        """What was written and is not expected yet"""
        text = COLOR.sub(b"", TELNET_COMMAND.sub(b"", self.raw))
        text = text.replace(b"\r", b"").replace(b"\0", b"")
        return text.decode("utf-8", "replace")[self.start:]

    def type(self, text):
        self.write(text.encode())

    def expect(self, text, timeout=TIMEOUT_S):
        """Wait until this appears. Returns what was before it, and forgets all of it."""
        deadline = time.monotonic() + timeout
        while text not in self.screen:
            data = self.read(max(deadline - time.monotonic(), 0))
            if not data and time.monotonic() >= deadline:
                raise AssertionError(
                    f"Expected {text!r}, but the terminal shows {self.screen!r}")
            self.raw += data
        before = self.screen.split(text, 1)[0]
        self.start += len(before) + len(text)
        return before

    def wait(self, seconds):
        """Continue to read for this time"""
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            self.raw += self.read(max(deadline - time.monotonic(), 0))

    def paused(self):
        """Until the end of this context, nobody reads what is typed. Then all of it arrives at once."""
        return contextlib.nullcontext()

    def start_command(self, command):
        self.command = command
        # The shell does not repeat what is typed, but it can go to a new line
        self.type(command + "\r")

    def finish_command(self, timeout=TIMEOUT_S):
        """Returns the output of the last command, and if it succeeded"""
        output = self.expect(self.prompt, timeout)
        command = self.command
        self.start_command(self.status_command)
        status = self.expect(self.prompt).strip()
        #: The exit status of the last command, or None if the shell did not tell a number
        self.status = int(status) if re.fullmatch(r"-?\d+", status) else None
        success = status == "0"
        self.finished.append((command, success))
        return output.removeprefix("\n"), success

    def synchronize(self):
        """Forget everything until now, and wait for a new prompt"""
        self.start += len(self.screen)
        self.type("\r")
        self.wait(0.5)
        self.start += len(self.screen)

    def run(self, command, timeout=TIMEOUT_S):
        self.start_command(command)
        return self.finish_command(timeout)


class ProcessTerminal(Terminal):
    """A program in a pseudo-terminal"""

    def __init__(self, command, raw=False, **options):
        super().__init__()
        self.fd, child = pty.openpty()
        if raw:
            # The shell is not in this computer, so the keys are not for this terminal
            tty.setraw(child)
        self.process = subprocess.Popen(
            command, stdin=child, stdout=child, stderr=child,
            start_new_session=True, preexec_fn=lambda: fcntl.ioctl(0, termios.TIOCSCTTY, 0), **options)
        os.close(child)

    def read(self, timeout):
        if not select.select([self.fd], [], [], timeout)[0]:
            return b""
        try:
            data = os.read(self.fd, 65536)
        except OSError as e:
            raise Ended(f"The program ended: {self.screen!r}") from e
        if not data:
            # This is how macOS tells it
            raise Ended(f"The program ended: {self.screen!r}")
        return data

    def write(self, data):
        # As fast as a person who pastes something. A serial port has no flow control.
        for i in range(0, len(data), 16):
            os.write(self.fd, data[i:i + 16])
            time.sleep(0.002)

    def close(self):
        if self.process.returncode is not None:
            return
        try:
            os.killpg(self.process.pid, signal.SIGKILL)
        except (ProcessLookupError, PermissionError):
            # It has ended. macOS returns the second one.
            pass
        # On macOS, it cannot end before somebody has read its output, or closes this
        os.close(self.fd)
        self.process.wait()


class LinuxTerminal(ProcessTerminal):
    prompt = "\nocre-test$ "
    status_command = "echo $?"

    def __init__(self, setup, directory):
        environment = {**os.environ, "TERM": "dumb", "PS1": self.prompt}
        super().__init__(["sh", "-i"], cwd=directory, env=environment)
        os.set_blocking(self.fd, True)
        self.type(f"stty -echo; {setup}\r")
        self.wait(0.3)
        self.type("echo READY\r")
        self.expect("READY\n")
        self.expect(self.prompt)


class ZephyrShell:
    status_command = "retval"

    def setup(self):
        self.type("\r")
        self.expect("$ ", 60)
        self.type("shell echo off\r")
        self.wait(0.5)
        self.start = len(self.screen) + self.start
        self.type("retval\r")
        self.expect(self.prompt)

    def synchronize(self):
        super().synchronize()
        # A new telnet connection turns it on again
        self.type("shell echo off\r")
        self.wait(0.5)
        self.start += len(self.screen)


class ConsoleTerminal(ZephyrShell, ProcessTerminal):
    """The console of the simulator or of QEMU"""
    prompt = "ocre:~$ "

    def __init__(self, build_dir):
        super().__init__(["west", "build", "-d",
                          build_dir, "-t", "run"], raw=True)
        # It can still have to build something
        self.expect(self.prompt, 120)
        self.setup()

    @contextlib.contextmanager
    def paused(self):
        # This also happens by itself if the computer is busy
        os.killpg(self.process.pid, signal.SIGSTOP)
        try:
            yield
        finally:
            os.killpg(self.process.pid, signal.SIGCONT)


class SerialPort(Terminal):
    """The console of a real board"""

    def __init__(self, path):
        super().__init__()
        self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        tty.setraw(self.fd)
        attributes = termios.tcgetattr(self.fd)
        attributes[4] = attributes[5] = termios.B115200
        termios.tcsetattr(self.fd, termios.TCSANOW, attributes)

    def read(self, timeout):
        if not select.select([self.fd], [], [], timeout)[0]:
            return b""
        return os.read(self.fd, 65536)

    def write(self, data):
        # There is no flow control, and the buffer of the board is small
        for byte in data:
            os.write(self.fd, bytes([byte]))
            time.sleep(0.002)

    def close(self):
        os.close(self.fd)


class SerialTerminal(ZephyrShell, SerialPort):
    prompt = "ocre:~$ "

    def __init__(self, path):
        super().__init__(path)
        self.setup()

    def close(self):
        # As before the test
        self.type("shell echo on\r")
        self.wait(0.3)
        super().close()


class SocketTerminal(Terminal):
    """A telnet client"""

    # The Enter key
    enter = b"\r\0"

    def __init__(self, host, port, in_use=False):
        super().__init__()
        self.socket = socket.create_connection((host, port), TIMEOUT_S)
        # IAC DO ECHO, IAC DO SUPPRESS-GO-AHEAD: send each key immediately
        self.write(bytes([255, 253, 1, 255, 253, 3]))
        if in_use:
            # A command is still running
            self.wait(0.5)
            self.start += len(self.screen)
        else:
            self.setup()

    def read(self, timeout):
        if not select.select([self.socket], [], [], timeout)[0]:
            return b""
        data = self.socket.recv(65536)
        if not data:
            raise Ended(f"The connection was closed: {self.screen!r}")
        return data

    def write(self, data):
        self.socket.sendall(data.replace(b"\r", self.enter))

    def close(self):
        self.socket.close()


class TelnetTerminal(ZephyrShell, SocketTerminal):
    prompt = "~$ "


class NuttxShell:
    prompt = "nsh> "
    status_command = "echo $?"
    is_paused = False

    # It tells the number of each program that it starts for a pipe
    background = re.compile(r"^sh \[\d+:\d+\]\n", re.MULTILINE)

    def setup(self):
        self.type("\r")
        self.expect(self.prompt, 60)
        self.synchronize()
        # The files of the test
        self.run("cd /tmp")

    def finish_command(self, timeout=TIMEOUT_S):
        output, success = super().finish_command(timeout)
        return self.background.sub("", output), success

    def start_command(self, command):
        super().start_command(command)
        if not self.is_paused:
            self.skip_echo()

    def skip_echo(self):
        # It repeats what is typed
        self.expect(self.command + "\n")


class NuttxConsoleTerminal(NuttxShell, ProcessTerminal):
    """The console of the simulator or of QEMU"""

    def __init__(self, command, directory):
        super().__init__(command, raw=True, cwd=directory)
        self.setup()

    @contextlib.contextmanager
    def paused(self):
        self.is_paused = True
        with ConsoleTerminal.paused(self):
            yield
        self.is_paused = False
        self.skip_echo()


class NuttxSerialTerminal(NuttxShell, SerialPort):
    def __init__(self, path):
        super().__init__(path)
        self.setup()


class NuttxSshTerminal(NuttxShell, ProcessTerminal):
    """A session of its SSH server"""

    def __init__(self, address, port, known_hosts, user, password):
        # Nothing of the user of this computer is used. A board that just got its address can need some seconds.
        super().__init__(["ssh", "-F", "/dev/null", "-tt", "-e", "none", "-p", str(port), "-l", user,
                          "-o", "ConnectionAttempts=10",
                          "-o", "PreferredAuthentications=password", "-o", "NumberOfPasswordPrompts=1",
                          "-o", "StrictHostKeyChecking=accept-new", "-o", "UserKnownHostsFile=" + known_hosts,
                          "-o", "LogLevel=ERROR", address], raw=True)
        try:
            self.expect("password: ")
            self.type(password + "\n")
            self.setup()
        except BaseException:
            # Nobody gets this object, so nobody else can close it
            self.close()
            raise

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
import subprocess
import sys
import termios
import time
import tty

TIMEOUT_S = 20

COLOR = re.compile(rb"\x1b\[[0-9;?]*[A-Za-z]")


class Ended(AssertionError):
    """There is nothing at the other end anymore"""


class Terminal:
    """The command line. Everything is text, and the lines end with \\n."""

    # What the shell prints when it waits for a command
    prompt = None

    # Command of the shell that prints the status of the last one, and nothing else
    status_command = None

    # The messages of the system, which can be between the lines of the output. They are not on the screen of the test.
    log = None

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
        text = self.log.sub(b"", self.raw) if self.log else self.raw
        text = COLOR.sub(b"", text)
        text = text.replace(b"\r", b"").replace(b"\0", b"")
        return text.decode("utf-8", "replace")[self.start:]

    def type(self, text):
        self.write(text.encode())

    def paste(self, text):
        """The same as type(), but faster if the terminal can stop the writer until there is space"""
        self.type(text)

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

    def wait_for_shell(self, prompt):
        """The first thing to do with a shell that can still be starting"""
        for attempt in range(12):
            # Something that is printed while a serial port is opened can be damaged, and with it the prompt
            self.type("\r")
            try:
                self.expect(prompt, 5)
                return
            except Ended:
                raise
            except AssertionError:
                if attempt == 11:
                    raise

    def synchronize(self):
        """Forget everything until now, and wait for a new prompt"""
        self.type("\r")
        self.wait(0.5)
        # Not before: a message of the log can still be incomplete then, and it is only removed when it is complete
        self.start += len(self.screen)

    def run(self, command, timeout=TIMEOUT_S):
        self.start_command(command)
        return self.finish_command(timeout)


@contextlib.contextmanager
def lock_coverage(build_dir):
    """Each simulator adds what it has executed to the same files when it ends. In NuttX, nothing locks them."""
    with open(os.path.join(build_dir, "coverage.lock"), "wb") as file:
        fcntl.flock(file, fcntl.LOCK_EX)
        yield


def qemu_command(build_dir, directory, address):
    """What `west build -t run` executes, for one of several that run at the same time"""
    commands = subprocess.run(["ninja", "-C", build_dir, "-t", "commands", "run_qemu"],
                              check=True, stdout=subprocess.PIPE, text=True).stdout
    command, = (line for line in commands.splitlines()
                if "qemu-system-" in line)
    for old, new in (("-pidfile ", f"-pidfile {directory}/"), ("hostfwd=tcp:127.0.0.1:", f"hostfwd=tcp:{address}:"),
                     ("hostfwd=udp:127.0.0.1:", f"hostfwd=udp:{address}:")):
        if old not in command and "udp" not in old:
            raise AssertionError(f"{old!r} is not in the command: {command}")
        command = command.replace(old, new)
    return ["sh", "-c", command]


class ProcessTerminal(Terminal):
    """A program in a pseudo-terminal"""
    # A program only writes the data of its coverage when it ends. Then this tells it to end.
    ask_to_end = None
    build_dir = None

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
        if self.ask_to_end:
            with lock_coverage(self.build_dir):
                self.end()
        try:
            os.killpg(self.process.pid, signal.SIGKILL)
        except (ProcessLookupError, PermissionError):
            # It has ended. macOS returns the second one.
            pass
        # On macOS, it cannot end before somebody has read its output, or closes this
        os.close(self.fd)
        self.process.wait()

    def end(self):
        deadline = time.monotonic() + TIMEOUT_S
        try:
            self.ask_to_end()
            while time.monotonic() < deadline:
                self.read(0.1)
        except (Ended, OSError):
            with contextlib.suppress(subprocess.TimeoutExpired):
                self.process.wait(TIMEOUT_S)
                return
        print("The program did not end, so its coverage is lost", file=sys.stderr)


class LinuxTerminal(ProcessTerminal):
    prompt = "\nocre-test$ "
    status_command = "echo $?"

    def __init__(self, setup, directory):
        environment = {**os.environ, "TERM": "dumb", "PS1": self.prompt}
        super().__init__(["sh", "-i"], cwd=directory, env=environment)
        os.set_blocking(self.fd, True)
        self.type(f"stty -echo; {setup}\r")
        # If the shell is slow to start, the terminal still repeats this. That must not look like the answer.
        self.type("echo REA''DY\r")
        self.expect("READY\n")
        self.expect(self.prompt)

    def paste(self, text):
        data = text.encode()
        while data:
            data = data[os.write(self.fd, data[:4096]):]


class ZephyrShell:
    status_command = "retval"

    # A message of the log. If the shell waits for a command, it first removes the prompt, and shows it again after it.
    log = re.compile(rb"(?P<erased>\x1b\[\d+D\x1b\[J)?"
                     rb"(?:(?:\x1b\[[0-9;]*m)*\[\d\d:\d\d:\d\d\.\d{3},\d{3}\] (?:\x1b\[[0-9;]*m)*<\w{3}> [^\n]*(?:\n|$))+"
                     rb"(?(erased)(?:(?:\x1b\[[0-9;]*m)*ocre:~\$ )?)")

    def setup(self):
        self.wait_for_shell("$ ")
        self.type("shell echo off\r")
        self.wait(0.5)
        self.start = len(self.screen) + self.start
        self.type("retval\r")
        self.expect(self.prompt)

    def synchronize(self):
        super().synchronize()
        # A new connection turns it on again
        self.type("shell echo off\r")
        self.wait(0.5)
        self.start += len(self.screen)


class ConsoleTerminal(ZephyrShell, ProcessTerminal):
    """The console of the simulator or of QEMU"""
    prompt = "ocre:~$ "

    def __init__(self, build_dir, coverage=False, directory=None, address=None):
        """The directory and the address are only for one of several that run at the same time"""
        self.build_dir = build_dir
        if coverage:
            self.ask_to_end = lambda: os.killpg(
                self.process.pid, signal.SIGTERM)
        program = os.path.abspath(os.path.join(
            build_dir, "zephyr", "zephyr.exe"))
        if os.path.exists(program):
            # The simulator. The flash is a file in the current directory.
            super().__init__([program], raw=True, cwd=directory or build_dir)
        elif directory:
            super().__init__(qemu_command(build_dir, directory, address), raw=True)
        else:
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
        if self.fd is not None:
            os.close(self.fd)
            self.fd = None


class SerialTerminal(ZephyrShell, SerialPort):
    prompt = "ocre:~$ "

    def __init__(self, path):
        super().__init__(path)
        self.setup()

    def close(self):
        if self.fd is not None:
            # As before the test
            self.type("shell echo on\r")
            self.wait(0.3)
        super().close()


class SshTerminal(ProcessTerminal):
    """A session of the SSH server of a device"""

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


class ZephyrSshTerminal(ZephyrShell, SshTerminal):
    prompt = "ocre:~$ "


class NuttxShell:
    prompt = "nsh> "
    status_command = "echo $?"
    is_paused = False
    log = re.compile(rb"<(?:err|wrn|inf|dbg)> \w+: [^\n]*(?:\n|$)")

    # It tells the number of each program that it starts for a pipe
    background = re.compile(r"^sh \[\d+:\d+\]\n", re.MULTILINE)

    def setup(self):
        self.wait_for_shell(self.prompt)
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

    def __init__(self, command, directory, coverage=False):
        # The program is in build_dir/nuttx
        self.build_dir = os.path.dirname(os.path.dirname(command[0]))
        if coverage:
            # After what is running now
            self.ask_to_end = lambda: self.write(b"\x03\r\npoweroff\r\n")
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


class NuttxSshTerminal(NuttxShell, SshTerminal):
    pass
